/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "convert.h"
#include "cam.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <gst/allocators/gstdmabuf.h>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <gst/video/video.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
constexpr uint32_t kR8 = 0x20203852, kGR88 = 0x38385247;	/* DRM_FORMAT_R8, DRM_FORMAT_GR88 */
constexpr int kSlots = 10;

const char *const kVertex = R"(#version 300 es
out vec2 at; void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); at = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); })";

/* Brightness of 4x4 pixels, for the motion */
const char *const kSmall = R"(#version 300 es
precision highp float; uniform sampler2D image; uniform vec2 step; in vec2 at; out float y;
void main() { vec3 c = texture(image, at + step).rgb + texture(image, at - step).rgb + texture(image, at + vec2(step.x, -step.y)).rgb + texture(image, at + vec2(-step.x, step.y)).rgb; y = dot(c, vec3(0.053, 0.179, 0.018)); })";

/* Sharper than linear between the pixels (Catmull-Rom without the corners): images which are moved again and again would get soft otherwise */
const std::string kCubic = R"(
vec3 cubic(mediump sampler2D t, highp vec2 p, highp vec2 size) {
	highp vec2 c = floor(p - 0.5) + 0.5; vec2 f = p - c, w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;
	highp vec2 a = (c - 1.0) / size, b = (c + w2 / w12) / size, d = (c + 2.0) / size;
	float wt = w12.x * w0.y, wl = w0.x * w12.y, wm = w12.x * w12.y, wr = w3.x * w12.y, wb = w12.x * w3.y;
	return max((texture(t, vec2(b.x, a.y)).rgb * wt + texture(t, vec2(a.x, b.y)).rgb * wl + texture(t, b).rgb * wm + texture(t, vec2(d.x, b.y)).rgb * wr + texture(t, vec2(b.x, d.y)).rgb * wb) / (wt + wl + wm + wr + wb), 0.0);
})";

/* Where does the image show the same as the one before? Compared is the average of 4x4 pixels, there the noise is small. A quarter of the size is enough for this */
const char *const kSame = R"(#version 300 es
precision mediump float; uniform sampler2D image, before; uniform highp vec2 size; uniform highp vec4 motion; uniform vec4 mixing; in highp vec2 at; out vec2 result;
void main() {
	highp vec2 d = (at - 0.5) * size, q = at * size + motion.xy + motion.z * vec2(-d.y, d.x) + motion.w * d, o = 1.0 / size, p = vec2(o.x, -o.y), u = q / size;
	if (any(lessThan(q, vec2(4.0))) || any(greaterThan(q, size - 4.0))) { result = vec2(0.0); return; }
	vec3 now = texture(image, at + o).rgb + texture(image, at - o).rgb + texture(image, at + p).rgb + texture(image, at - p).rgb;
	vec3 t0 = texture(before, u + o).rgb, t1 = texture(before, u - o).rgb, t2 = texture(before, u + p).rgb, t3 = texture(before, u - p).rgb, then = (t0 + t1 + t2 + t3) * mixing.w;
	/* In flat parts a simple look at the image before is enough */
	vec3 most = max(max(t0, t1), max(t2, t3)) - min(min(t0, t1), min(t2, t3)); result.g = step(mixing.y * 1.2, max(most.g, 0.5 * (most.r + most.b)));
	vec3 e = abs(now - then) * 0.25; result.r = mixing.x * (1.0 - smoothstep(mixing.y, mixing.z, max(dot(e, vec3(0.3, 0.55, 0.15)), 0.5 * max(e.r, e.b)))); })";

/* Mix with the image before, moved accordingly */
const std::string kClean = R"(#version 300 es
precision mediump float; uniform sampler2D image, before, same; uniform highp vec2 size; uniform highp vec4 motion; uniform vec4 mixing; in highp vec2 at; out vec4 result;)" + kCubic + R"(
void main() {
	vec3 c = texture(image, at).rgb; vec2 s = texture(same, at).rg; float w = s.r; highp vec2 d = (at - 0.5) * size, q = at * size + motion.xy + motion.z * vec2(-d.y, d.x) + motion.w * d;
	if (w > 0.02) c = mix(c, (s.g > 0.05 ? cubic(before, q, size) : texture(before, q / size).rgb) * mixing.w, w);
	result = vec4(c, 1.0); })";
const char *const kCopy = R"(#version 300 es
precision mediump float; uniform sampler2D image; in highp vec2 at; out vec4 result; void main() { result = texture(image, at); })";

/* BT.709, 16..235. place: shift, cosine and sine of the turn, times the size of a pixel */
const std::string kPlace = R"(#version 300 es
precision mediump float; uniform sampler2D image; uniform highp vec2 size, small; uniform highp vec4 place; uniform highp vec2 tone; in highp vec2 at;
vec3 bright(vec3 c) { highp vec3 x = clamp((c - tone.x) / (1.0 - tone.x), 0.0, 1.0); return tone.y * x / (1.0 + (tone.y - 1.0) * x * x); }
highp vec2 spot(highp vec2 o) { highp vec2 d = (at - 0.5) * small + o; return size * 0.5 + place.xy + vec2(place.z * d.x - place.w * d.y, place.w * d.x + place.z * d.y); }
)";
const std::string kLuma = kPlace + "out float y;" + kCubic + R"(
void main() { y = 16.0 / 255.0 + 219.0 / 255.0 * dot(bright(cubic(image, spot(vec2(0.0)), size)), vec3(0.2126, 0.7152, 0.0722)); })";
/* Half the size; the colour belongs to the left one of two pixels: weights 1 2 1 */
const std::string kChroma = kPlace + R"(out vec2 uv;
void main() { vec3 c = bright(0.5 * (texture(image, spot(vec2(-1.0, 0.0)) / size).rgb + texture(image, spot(vec2(0.0)) / size).rgb));
	float y = dot(c, vec3(0.2126, 0.7152, 0.0722)); uv = 128.0 / 255.0 + 224.0 / 255.0 * vec2((c.b - y) / 1.8556, (c.r - y) / 1.5748); })";

void sync(int fd, uint64_t flags) { dma_buf_sync s{ flags }; ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); }
int allocate(int heap, size_t size) { dma_heap_allocation_data d = {}; d.len = size; d.fd_flags = O_RDWR | O_CLOEXEC; if (ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &d)) { perror("recording: memory"); return -1; } return d.fd; }
}

struct Converter::State {
	struct Slot { int fd = -1; GstMemory *memory = nullptr; GLuint tex[2] = {}, fbo[2] = {}; EGLImageKHR image[2] = {}; std::atomic<bool> used{ false }; };
	struct Source { ino_t inode; unsigned offset; EGLImageKHR image; GLuint tex; };
	EGLDisplay display = EGL_NO_DISPLAY; EGLContext context = EGL_NO_CONTEXT; enum { kPSmall, kPSame, kPClean, kPLuma, kPChroma, kPCopy, kPrograms }; GLuint program[kPrograms] = {}, vao = 0, same = 0, sameFbo = 0;
	/* The last images, mixed. The picture is made of the oldest one */
	static constexpr int kKept = 14; GLuint kept[kKept] = {}, keptFbo[kKept] = {}; int64_t times[kKept] = {}; float zooms[kKept] = {}; int64_t images = 0, mixed = 0, pictures = 0;
	static constexpr int kSmallStride = 512; static constexpr size_t kSmallSize = kSmallStride * MotionFinder::kHeight; struct Small { int fd = -1; uint8_t *map = nullptr; EGLImageKHR image = EGL_NO_IMAGE_KHR; GLuint tex = 0, fbo = 0; } smalls[2];
	MotionFinder finder; Stabiliser stabiliser{ kKept - 2 }; Options options; Info infos[kKept]; int inWidth = 0, inHeight = 0; std::function<void(GstBuffer *, int64_t, const Info &)> ready;

	/* An image on its way */
	struct Image { Preview view; int64_t time; float zoom; std::function<void()> done; GLuint tex = 0; int small = 0; Motion motion; bool found = false; float noise = 0, gain = 1; Tone tone; };
	std::mutex lock; std::condition_variable news; std::deque<Image> waiting; bool end = false, drop = false; std::thread work;
	/* The thread for the motion gets one image at a time */
	std::mutex findLock; std::condition_variable findNews; Image *find = nullptr; bool findEnd = false; std::thread finding;
	Times spent; int behind = 0; std::atomic<int> step{ 0 };
	int width = 0, height = 0, lines = 0; size_t size = 0; Slot slots[kSlots]; std::vector<Source> sources; GstAllocator *allocator = nullptr;
	PFNEGLCREATEIMAGEKHRPROC createImage = nullptr; PFNEGLDESTROYIMAGEKHRPROC destroyImage = nullptr; PFNGLEGLIMAGETARGETTEXTURE2DOESPROC toTexture = nullptr;

	bool enter() { return eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context); }
	void leave() { eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); }

	void draw(GLuint fbo, int w, int h) { const GLenum all = GL_COLOR_ATTACHMENT0; glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, w, h); glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &all); glDrawArrays(GL_TRIANGLES, 0, 3); }
	static double now() { return g_get_monotonic_time() / 1000.0; }

	GLuint shader(const char *fragment)
	{
		GLuint p = glCreateProgram();
		for (auto [type, text] : { std::pair{ GL_VERTEX_SHADER, kVertex }, std::pair{ GL_FRAGMENT_SHADER, fragment } }) { GLuint s = glCreateShader(type); glShaderSource(s, 1, &text, nullptr); glCompileShader(s); glAttachShader(p, s); glDeleteShader(s); }
		glLinkProgram(p); GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (ok) return p;
		char log[500] = ""; glGetProgramInfoLog(p, sizeof(log), nullptr, log); fprintf(stderr, "recording: shader: %s\n", log); glDeleteProgram(p); return 0;
	}

	bool import(int fd, uint32_t format, int w, int h, unsigned offset, unsigned stride, EGLImageKHR &image, GLuint &tex, GLint filter)
	{
		const EGLint a[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_LINUX_DRM_FOURCC_EXT, static_cast<EGLint>(format), EGL_DMA_BUF_PLANE0_FD_EXT, fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, static_cast<EGLint>(offset), EGL_DMA_BUF_PLANE0_PITCH_EXT, static_cast<EGLint>(stride), EGL_NONE };
		image = createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a); if (image == EGL_NO_IMAGE_KHR) { fprintf(stderr, "recording: the GPU can't use this memory (%#x)\n", eglGetError()); return false; }
		glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); toTexture(GL_TEXTURE_2D, image);
		for (GLenum p : { GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER }) glTexParameteri(GL_TEXTURE_2D, p, filter);
		for (GLenum p : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T }) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
		return glGetError() == GL_NO_ERROR;
	}

	void set(int p, const char *name, float a, float b) { glUniform2f(glGetUniformLocation(program[p], name), a, b); }
	void set(int p, const char *name, float a, float b, float c, float d) { glUniform4f(glGetUniformLocation(program[p], name), a, b, c, d); }

	bool init(int iw, int ih, int w, int h, Options o)
	{
		auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT")); if (!platform) return false;
		display = platform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr); if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_ES_API)) return false;
		const EGLint wanted[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE }; context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, wanted); if (context == EGL_NO_CONTEXT || !enter()) return false;
		createImage = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR")); destroyImage = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR")); toTexture = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
		if (!createImage || !destroyImage || !toTexture) return false;
		const char *const texts[kPrograms] = { kSmall, kSame, kClean.c_str(), kLuma.c_str(), kChroma.c_str(), kCopy }; for (int i = 0; i < kPrograms; i++) { program[i] = shader(texts[i]); if (!program[i]) return false; }
		for (int i : { kPSame, kPClean }) { glUseProgram(program[i]); glUniform1i(glGetUniformLocation(program[i], "before"), 1); glUniform1i(glGetUniformLocation(program[i], "same"), 2); }
		glGenVertexArrays(1, &vao); inWidth = iw; inHeight = ih; options = o;
		auto target = [](GLuint &tex, GLuint &fbo, GLenum format, int w, int h) {
			glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexStorage2D(GL_TEXTURE_2D, 1, format, w, h);
			for (GLenum p : { GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER }) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
			for (GLenum p : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T }) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
			glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
			return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
		};
		bool memory = target(same, sameFbo, GL_RG8, iw / 4, ih / 4); for (int i = 0; i < kKept && memory; i++) memory = target(kept[i], keptFbo[i], GL_RGB10_A2, iw, ih);
		if (!memory) { fprintf(stderr, "recording: no memory on the GPU\n"); return false; }

		/* How the video chip wants it: 128 bytes per line, 32 lines, some space behind it */
		width = w; height = h; const int stride = (w + 127) & ~127; lines = (h + 31) & ~31; const size_t luma = static_cast<size_t>(stride) * lines; size = (luma + luma / 2 + 8192 + 4095) & ~size_t(4095);
		const int heap = open("/dev/dma_heap/system", O_RDWR | O_CLOEXEC); if (heap < 0) { perror("recording: /dev/dma_heap/system"); return false; }
		allocator = gst_dmabuf_allocator_new(); bool ok = true;
		for (int i = 0; i < 2 && ok; i++) {
			Small &t = smalls[i]; t.fd = allocate(heap, kSmallSize); void *m = t.fd < 0 ? MAP_FAILED : mmap(nullptr, kSmallSize, PROT_READ, MAP_SHARED, t.fd, 0); if (m != MAP_FAILED) t.map = static_cast<uint8_t *>(m);
			ok = t.map && import(t.fd, kR8, MotionFinder::kWidth, MotionFinder::kHeight, 0, kSmallStride, t.image, t.tex, GL_NEAREST);
			if (ok) { glGenFramebuffers(1, &t.fbo); glBindFramebuffer(GL_FRAMEBUFFER, t.fbo); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0); ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE; }
		}
		if (ok) for (Slot &s : slots) {
			s.fd = allocate(heap, size); if (s.fd < 0) { ok = false; break; }
			 s.memory = gst_dmabuf_allocator_alloc(allocator, s.fd, size);	/* closes it at the end */
			const uint32_t format[2] = { kR8, kGR88 };
			for (int i = 0; i < 2 && ok; i++) {
				ok = import(s.fd, format[i], i ? w / 2 : w, i ? h / 2 : h, i ? luma : 0, stride, s.image[i], s.tex[i], GL_NEAREST); if (!ok) break;
				glGenFramebuffers(1, &s.fbo[i]); glBindFramebuffer(GL_FRAMEBUFFER, s.fbo[i]); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.tex[i], 0);
				if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "recording: the GPU can't write part %d\n", i); ok = false; }
			}
			if (!ok) break;
		}
		close(heap); leave(); return ok;
	}

	/* In the thread that worked with the GPU, or before that began */
	void closeGpu()
	{
		if (context != EGL_NO_CONTEXT && enter()) {
			for (Slot &s : slots) for (int i = 0; i < 2; i++) { if (s.fbo[i]) glDeleteFramebuffers(1, &s.fbo[i]); if (s.tex[i]) glDeleteTextures(1, &s.tex[i]); if (s.image[i]) destroyImage(display, s.image[i]); }
			for (Source &s : sources) { glDeleteTextures(1, &s.tex); destroyImage(display, s.image); }
			for (GLuint p : program) if (p) glDeleteProgram(p);
			if (vao) glDeleteVertexArrays(1, &vao);
			glDeleteTextures(kKept, kept); glDeleteFramebuffers(kKept, keptFbo); glDeleteTextures(1, &same); glDeleteFramebuffers(1, &sameFbo);
			for (Small &t : smalls) { if (t.fbo) glDeleteFramebuffers(1, &t.fbo); if (t.tex) glDeleteTextures(1, &t.tex); if (t.image != EGL_NO_IMAGE_KHR) destroyImage(display, t.image); }
			leave();
		}
		if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);	/* the display is shared with everybody else in this program */
		context = EGL_NO_CONTEXT;
	}

	~State()
	{
		closeGpu();
		for (Small &t : smalls) { if (t.map) munmap(t.map, kSmallSize); if (t.fd >= 0) close(t.fd); }
		for (Slot &s : slots) if (s.memory) gst_memory_unref(s.memory); else if (s.fd >= 0) close(s.fd);
		if (allocator) gst_object_unref(allocator);
	}

	GLuint source(const Preview &p)
	{
		struct stat st; if (fstat(p.fd, &st)) return 0;
		for (const Source &s : sources) if (s.inode == st.st_ino && s.offset == p.offset) return s.tex;
		Source s{ st.st_ino, p.offset, EGL_NO_IMAGE_KHR, 0 }; if (!import(p.fd, p.fourcc, p.width, p.height, p.offset, p.stride, s.image, s.tex, GL_LINEAR)) return 0;
		sources.push_back(s); return s.tex;
	}

	/* The motion of one image after the other, on a fast core: the thread hardly has a pause, but the scheduler sees that too late */
	void findLoop()
	{
		pthread_setname_np(pthread_self(), "motion"); cpu_set_t fast; CPU_ZERO(&fast); CPU_SET(6, &fast); CPU_SET(7, &fast); sched_setaffinity(0, sizeof(fast), &fast);
		std::unique_lock<std::mutex> l(findLock);
		for (;;) {
			findNews.wait(l, [&] { return find || findEnd; }); if (!find) return;
			Image &i = *find; const Small &t = smalls[i.small]; const double begin = now(); l.unlock();
			sync(t.fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ); i.found = finder.find(t.map, kSmallStride, i.motion); if (options.tone) i.tone = Tone::of(t.map, kSmallStride, MotionFinder::kWidth, MotionFinder::kHeight, finder.noise()); sync(t.fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
			const float k = static_cast<float>(inWidth) / MotionFinder::kWidth; i.motion.x *= k; i.motion.y *= k; i.noise = finder.noise(); i.gain = finder.gain();
			l.lock(); spent.motion += now() - begin; find = nullptr; findNews.notify_all();
		}
	}

	bool begin(Image &i)
	{
		i.tex = source(i.view); if (!i.tex) return false;
		i.small = images & 1; const double t = now(); images++;
		if (options.calm || options.clean || options.tone) {
			glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, i.tex); glUseProgram(program[kPSmall]); set(kPSmall, "step", .25f / MotionFinder::kWidth, .25f / MotionFinder::kHeight); draw(smalls[i.small].fbo, MotionFinder::kWidth, MotionFinder::kHeight); glFinish();
		}
		spent.small += now() - t; return true;
	}

	/* The more noise, the more images. What differs by more than the noise isn't mixed */
	void mix(Image &i)
	{
		const double t = now(); const int at = mixed % kKept, before = (at + kKept - 1) % kKept; mixed++; glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, i.tex);
		if (i.found && options.clean && !spent.simple) {
			glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, kept[before]); glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, 0);
			for (int p : { kPSame, kPClean }) {
				glUseProgram(program[p]); set(p, "size", inWidth, inHeight); set(p, "motion", i.motion.x, i.motion.y, i.motion.turn, i.motion.grow); set(p, "mixing", std::clamp(.45f + .3f * i.noise, .5f, .9f), (.7f + 1.8f * i.noise) / 255, (2 + 4.5f * i.noise) / 255, i.gain);
				if (p == kPSame) { draw(sameFbo, inWidth / 4, inHeight / 4); glBindTexture(GL_TEXTURE_2D, same); } else draw(keptFbo[at], inWidth, inHeight);
			}
		} else { glUseProgram(program[kPCopy]); draw(keptFbo[at], inWidth, inHeight); }
		glFinish(); spent.mixing += now() - t; if (i.done) i.done();
		times[at] = i.time; zooms[at] = std::max(i.zoom, 1.0f); infos[at].motion = i.motion; infos[at].noise = i.noise; infos[at].wanted = i.tone; const float part = 1 / (kReserve * zooms[at]); auto room = Stabiliser::roomFor(inWidth, inHeight, part, part);
		/* With zoom there is more space, but a picture that hardly follows the camera any more feels strange */
		const auto normal = Stabiliser::roomFor(inWidth, inHeight, 1 / kReserve, 1 / kReserve); room.x = std::min(room.x, normal.x); room.y = std::min(room.y, normal.y); room.turn = std::min(room.turn, normal.turn); if (!options.calm) room = {};
		stabiliser.add(i.motion, room);
	}

	/* Slowly, otherwise the brightness would jump whenever something passes by. The next images are known already */
	Tone toneNow; bool toneBegun = false;
	Tone nextTone(int from)
	{
		Tone sum{ 0, 0 }; int n = 0; for (int k = from; k != static_cast<int>(mixed % kKept); k = (k + 1) % kKept) { sum.black += infos[k].wanted.black; sum.gain += infos[k].wanted.gain; n++; }
		if (n) { const float part = toneBegun ? .05f : 1; toneNow.black += part * (sum.black / n - toneNow.black); toneNow.gain += part * (sum.gain / n - toneNow.gain); toneBegun = true; } return toneNow;
	}

	/* false: nothing to do yet */
	bool picture(const std::shared_ptr<State> &self, bool last)
	{
		if (!stabiliser.ready(last || !options.calm)) return false;
		const double t = now(); const Motion place = stabiliser.take(); const int from = pictures++ % kKept; infos[from].place = place; infos[from].tone = nextTone(from); Slot *slot = nullptr;
		/* At the end there is time to wait for the video chip, before that an image without memory is lost */
		for (int tries = 0; !slot && tries < (last ? 300 : 3); tries++) { for (auto &i : slots) if (!i.used) { slot = &i; break; } if (!slot) g_usleep(3000); }
		if (!slot) { spent.noMemory++; return true; }
		const float pixel = inWidth / (kReserve * zooms[from] * width); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, kept[from]);
		for (int i = 0; i < 2; i++) {
			const int p = kPLuma + i; glUseProgram(program[p]); set(p, "size", inWidth, inHeight); set(p, "small", width, height); set(p, "place", place.x, place.y, std::cos(place.turn) * pixel, std::sin(place.turn) * pixel); set(p, "tone", infos[from].tone.black, infos[from].tone.gain); draw(slot->fbo[i], i ? width / 2 : width, i ? height / 2 : height);
		}
		glFinish(); spent.picture += now() - t;

		GstBuffer *b = gst_buffer_new(); gst_buffer_append_memory(b, gst_memory_ref(slot->memory)); const int stride = (width + 127) & ~127; gsize offsets[4] = { 0, static_cast<gsize>(stride) * lines }; gint strides[4] = { stride, stride };
		gst_buffer_add_video_meta_full(b, GST_VIDEO_FRAME_FLAG_NONE, GST_VIDEO_FORMAT_NV12, width, height, 2, offsets, strides);
		/* The memory is free again when nobody needs the buffer any more, that can be after the end of this object */
		slot->used = true; struct Note { std::shared_ptr<State> state; Slot *slot; };
		gst_mini_object_weak_ref(GST_MINI_OBJECT(b), [](gpointer p, GstMiniObject *) { auto *n = static_cast<Note *>(p); n->slot->used = false; delete n; }, new Note{ self, slot });
		ready(b, times[from], infos[from]); return true;
	}

	/* Memory only becomes real when it's used for the first time */
	void touch()
	{
		glClearColor(0, 0, 0, 1); auto one = [](GLuint fbo) { if (fbo) { glBindFramebuffer(GL_FRAMEBUFFER, fbo); glClear(GL_COLOR_BUFFER_BIT); glFinish(); } };
		for (GLuint f : keptFbo) { { std::lock_guard<std::mutex> l(lock); if (end || !waiting.empty()) return; } one(f); }
		one(sameFbo); for (auto &t : smalls) one(t.fbo); for (auto &t : slots) for (GLuint f : t.fbo) one(f);
	}

	void workLoop(std::shared_ptr<State> self)
	{
		pthread_setname_np(pthread_self(), "video-gpu"); enter(); glBindVertexArray(vao); glDisable(GL_BLEND); glDisable(GL_DITHER); touch(); std::unique_ptr<Image> now, next; bool last = false;
		for (;;) {
			{
				step = 1; std::unique_lock<std::mutex> l(lock); news.wait(l, [&] { return !waiting.empty() || end; });
				if (drop) { for (Image &i : waiting) if (i.done) i.done(); waiting.clear(); }
				next.reset(); if (!waiting.empty()) { next = std::make_unique<Image>(std::move(waiting.front())); waiting.pop_front(); }
				last = !next && end;
				/* Three waiting images again and again: better a bit of noise than a video that stutters */
				behind = waiting.size() >= 3 ? behind + 1 : std::max(behind - 1, 0); if (behind > 25 && !spent.simple) { spent.simple = true; fprintf(stderr, "recording: the GPU is too slow for the noise reduction\n"); }
			}
			step = 2; if (next && !begin(*next)) { if (next->done) next->done(); next.reset(); }
			const bool look = options.calm || options.clean || options.tone;
			{
				/* The motion of the image before is ready by now, or soon */
				step = 3; std::unique_lock<std::mutex> l(findLock); findNews.wait(l, [&] { return !find; }); if (next && look) { find = next.get(); findNews.notify_all(); }
			}
			if (now) { step = 4; mix(*now); step = 5; while (picture(self, false)) ; now.reset(); }
			if (last) break;
			if (next) spent.images++;
			now = std::move(next);
		}
		if (!drop) while (picture(self, true)) ;
		{ std::lock_guard<std::mutex> l(findLock); findEnd = true; findNews.notify_all(); }
		finding.join(); closeGpu();
	}
};

std::unique_ptr<Converter> Converter::create(int inWidth, int inHeight, int width, int height, Options options, std::function<void(GstBuffer *, int64_t, const Info &)> ready)
{
	std::unique_ptr<Converter> c(new Converter); c->s_ = std::make_shared<State>(); State &s = *c->s_; if (!s.init(inWidth, inHeight, width, height, options)) { s.leave(); return nullptr; }
	s.ready = std::move(ready); s.finding = std::thread([&s] { s.findLoop(); }); s.work = std::thread([self = c->s_] { self->workLoop(self); }); return c;
}

Converter::~Converter() { { std::lock_guard<std::mutex> l(s_->lock); s_->drop = true; } finish(); }

bool Converter::add(const Preview &image, int64_t time, float zoom, std::function<void()> done)
{
	std::lock_guard<std::mutex> l(s_->lock); if (s_->end || s_->waiting.size() >= 6) return false;
	s_->waiting.push_back({ .view = image, .time = time, .zoom = zoom, .done = std::move(done) }); s_->news.notify_one(); return true;
}

void Converter::finish()
{
	{ std::lock_guard<std::mutex> l(s_->lock); s_->end = true; s_->news.notify_one(); }
	if (s_->work.joinable()) s_->work.join();
}

Converter::Times Converter::times() const { Times t = s_->spent; const double n = std::max(t.images, 1); t.small /= n; t.motion /= n; t.mixing /= n; t.picture /= n; return t; }

std::string Converter::state()
{
	std::lock_guard<std::mutex> l(s_->lock); std::lock_guard<std::mutex> f(s_->findLock); int used = 0; for (auto &i : s_->slots) used += i.used;
	char t[200]; snprintf(t, sizeof(t), "%zu waiting, step %d, looking for a motion %d, begun %d, mixed %d, pictures %d, memory in use %d", s_->waiting.size(), s_->step.load(), s_->find != nullptr, static_cast<int>(s_->images), static_cast<int>(s_->mixed), static_cast<int>(s_->pictures), used); return t;
}
