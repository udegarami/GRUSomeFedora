// SPDX-License-Identifier: MIT
#include <stdbool.h>
#include <stdio.h>
#include <dbus/dbus.h>
#include <string.h>
#include <alsa/asoundlib.h>

struct q6voiced {
	char card[64];
	snd_pcm_t *tx, *rx;
	bool wanted;		/* a call is up: the voice path should be open */
	unsigned int tries;	/* failed attempts for the current call */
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

static void q6voiced_open(struct q6voiced *v)
{
	int ret;

	if (v->tx)
		return; /* Already active */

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
	while (dbus_connection_read_write(conn, (v.wanted && !v.tx) ? 200 : -1)) {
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
	}

	return 0;
}
