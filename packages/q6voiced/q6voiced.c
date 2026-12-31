// SPDX-License-Identifier: MIT
#include <stdbool.h>
#include <stdio.h>
#include <dbus/dbus.h>
#include <string.h>
#include <alsa/asoundlib.h>

#define MAX_ROUTES 256

struct q6voiced {
	char card[64];
	snd_pcm_t *tx, *rx;
	bool wanted;		/* a call is up: the voice path should be open */
	unsigned int tries;	/* failed attempts for the current call */
	snd_ctl_t *ctl;		/* open during a call, to notice a change of the output */
	unsigned int numids[MAX_ROUTES], n_routes;
	unsigned long long route, seen;	/* the route the path was opened with; the one of the last look */
};

static void quiet_alsa(const char *file, int line, const char *function, int err, const char *fmt, ...)
{
}

static int q6voiced_open_one(snd_pcm_t **pcm, const char *card, snd_pcm_stream_t stream)
{
	int ret = snd_pcm_open(pcm, card, stream, SND_PCM_NONBLOCK);

	if (ret < 0) {
		*pcm = NULL;
		return ret;
	}
	ret = snd_pcm_set_params(*pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 1, 8000, 0, 500000);
	if (ret >= 0)
		ret = snd_pcm_prepare(*pcm);
	if (ret < 0) {
		snd_pcm_close(*pcm);
		*pcm = NULL;
	}
	return ret;
}

/*
 * The kernel driver reads the output (earpiece, loudspeaker) and the microphone once, when the
 * voice path starts. A change during the call only switches the old output off: silence. So look
 * at the mixer switches of the voice path during a call and open the path again when they change.
 */
static void routes_open(struct q6voiced *v)
{
	char name[sizeof(v->card)];
	snd_ctl_elem_list_t *list;
	unsigned int i, n;

	if (v->ctl)
		return;
	snprintf(name, sizeof(name), "%s", v->card);
	name[strcspn(name, ",")] = 0;
	v->n_routes = 0;
	if (snd_ctl_open(&v->ctl, name, SND_CTL_NONBLOCK) < 0) {
		v->ctl = NULL;
		return;
	}
	snd_ctl_elem_list_alloca(&list);
	if (snd_ctl_elem_list(v->ctl, list) < 0)
		return;
	n = snd_ctl_elem_list_get_count(list);
	if (snd_ctl_elem_list_alloc_space(list, n) < 0)
		return;
	if (snd_ctl_elem_list(v->ctl, list) >= 0) {
		n = snd_ctl_elem_list_get_used(list);
		for (i = 0; i < n && v->n_routes < MAX_ROUTES; i++) {
			const char *e = snd_ctl_elem_list_get_name(list, i);

			if (strstr(e, " Voice Mixer VoiceMMode1") || strstr(e, "VoiceMMode1 Capture Mixer "))
				v->numids[v->n_routes++] = snd_ctl_elem_list_get_numid(list, i);
		}
	}
	snd_ctl_elem_list_free_space(list);
}

static void routes_close(struct q6voiced *v)
{
	if (v->ctl)
		snd_ctl_close(v->ctl);
	v->ctl = NULL;
	v->n_routes = 0;
}

/* A number that stands for the set of switches that are on, 0 for none */
static unsigned long long routes_read(struct q6voiced *v)
{
	unsigned long long route = 0;
	snd_ctl_elem_value_t *val;
	unsigned int i;

	snd_ctl_elem_value_alloca(&val);
	for (i = 0; i < v->n_routes; i++) {
		snd_ctl_elem_value_clear(val);
		snd_ctl_elem_value_set_numid(val, v->numids[i]);
		if (snd_ctl_elem_read(v->ctl, val) >= 0 && snd_ctl_elem_value_get_integer(val, 0))
			route = route * 1000003 + v->numids[i];
	}
	return route;
}

static void q6voiced_open(struct q6voiced *v)
{
	int ret;

	if (v->tx)
		return; /* Already active */

	routes_open(v);
	v->route = v->seen = routes_read(v);

	/*
	 * Opening the PCM devices starts the stream.
	 * This should be replaced by a codec2codec link probably.
	 *
	 * The open is refused (-EINVAL) for as long as no voice route is set, that is
	 * until the sound server has switched the card to its call profile. That can
	 * happen well after the call started, so the main loop keeps trying.
	 */
	ret = q6voiced_open_one(&v->tx, v->card, SND_PCM_STREAM_CAPTURE);
	if (ret >= 0) {
		ret = q6voiced_open_one(&v->rx, v->card, SND_PCM_STREAM_PLAYBACK);
		if (ret < 0) {
			snd_pcm_close(v->tx);
			v->tx = NULL;
		}
	}
	if (ret < 0) {
		if (v->tries++ == 0)
			fprintf(stderr, "Voice path not ready yet (%s), trying again until the call ends.\n", snd_strerror(ret));
		return;
	}

	printf("PCM devices were opened (after %u failed tries).\n", v->tries);
	v->tries = 0;
}

static void q6voiced_close(struct q6voiced *v)
{
	if (!v->tx)
		return; /* Not active */

	snd_pcm_close(v->tx);
	snd_pcm_close(v->rx);
	v->rx = v->tx = NULL;

	printf("PCM devices were closed.\n");
}

/* During a call: has the output changed, and is the new one the same at two looks in a row? */
static void q6voiced_follow(struct q6voiced *v)
{
	unsigned long long now;

	if (!v->tx || !v->n_routes)
		return;
	now = routes_read(v);
	if (now && now != v->route && now == v->seen) {
		printf("The output changed during the call, opening the voice path again.\n");
		q6voiced_close(v);
		q6voiced_open(v);
	}
	v->seen = now;
}

static void q6voiced_call(struct q6voiced *v, bool up)
{
	v->wanted = up;
	if (up) {
		q6voiced_open(v);
	} else {
		if (!v->tx && v->tries)
			fprintf(stderr, "Call ended, the voice path was never ready (%u tries).\n", v->tries);
		v->tries = 0;
		q6voiced_close(v);
		routes_close(v);
	}
}

/* See ModemManager-enums.h */
enum MMCallState {
	MM_CALL_STATE_DIALING		= 1,
	MM_CALL_STATE_RINGING_OUT	= 2,
	MM_CALL_STATE_ACTIVE		= 4,
};

static bool mm_state_is_active(int state)
{
	/*
	 * Some modems seem to be incapable of reporting DIALING -> ACTIVE.
	 * Therefore we also consider DIALING/RINGING_OUT as active.
	 */
	switch (state) {
	case MM_CALL_STATE_DIALING:
	case MM_CALL_STATE_RINGING_OUT:
	case MM_CALL_STATE_ACTIVE:
		return true;
	default:
		return false;
	}
}

static void handle_signal(struct q6voiced *v, DBusMessage *msg, DBusError *err)
{
	// Check if the message is a signal from the correct interface and with the correct name
	// TODO: Should we also check the call state for oFono?
	if (dbus_message_is_signal(msg, "org.ofono.VoiceCallManager", "CallAdded")) {
		q6voiced_call(v, true);
	} else if (dbus_message_is_signal(msg, "org.ofono.VoiceCallManager", "CallRemoved")) {
		q6voiced_call(v, false);
	} else if (dbus_message_is_signal(msg, "org.freedesktop.ModemManager1.Call", "StateChanged")) {
		/*
		 * For ModemManager call objects are created in advance
		 * and not necessarily immediately started.
		 * Need to listen for call state changes.
		 */
		int old_state, new_state;

		if (!dbus_message_get_args(msg, err,
					   DBUS_TYPE_INT32, &old_state,
					   DBUS_TYPE_INT32, &new_state,
					   DBUS_TYPE_INVALID))
			return;

		if (old_state == new_state)
			return; /* No change */

		if (mm_state_is_active(new_state))
			q6voiced_call(v, true);
		else if (mm_state_is_active(old_state) && !mm_state_is_active(new_state))
			q6voiced_call(v, false);
	}
}

int main(int argc, char **argv)
{
	struct q6voiced v = {0};

	DBusMessage *msg;
	DBusConnection *conn;
	DBusError err;

	if (argc != 2) {
		fprintf(stderr, "Usage: q6voiced hw:<card>,<device>\n");
		return 1;
	}

	strlcpy(v.card, argv[1], sizeof(v.card) - 1);
	setvbuf(stdout, NULL, _IOLBF, 0);
	snd_lib_error_set_handler(quiet_alsa);

	// See: http://web.archive.org/web/20100309103206/http://dbus.freedesktop.org/doc/dbus/libdbus-tutorial.html
	// "Receiving a Signal"

	dbus_error_init(&err);

	conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
	if (dbus_error_is_set(&err)) {
		fprintf(stderr, "Connection error: %s\n", err.message);
		dbus_error_free(&err);
		return 1;
	}
	if (!conn)
		return 1;

	dbus_bus_add_match(conn, "type='signal',interface='org.ofono.VoiceCallManager'", &err);
	dbus_bus_add_match(conn, "type='signal',interface='org.freedesktop.ModemManager1.Call'", &err);
	dbus_connection_flush(conn);
	if (dbus_error_is_set(&err)) {
		fprintf(stderr, "Match error: %s\n", err.message);
		dbus_error_free(&err);
		return 1;
	}

	// Loop listening for signals being emmitted
	while (dbus_connection_read_write(conn, v.wanted ? 200 : -1)) {
		// We need to process all received messages
		while (msg = dbus_connection_pop_message(conn)) {
			handle_signal(&v, msg, &err);
			if (dbus_error_is_set(&err)) {
				fprintf(stderr, "Failed to handle signal: %s\n", err.message);
				dbus_error_free(&err);
			}

			dbus_message_unref(msg);
		}

		/* The call is up but the voice route was not there yet: try again */
		if (v.wanted && !v.tx)
			q6voiced_open(&v);
		else if (v.wanted)
			q6voiced_follow(&v);
	}

	return 0;
}
