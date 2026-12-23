/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 *
 * HD microphone: the automatic gain, and the system's FFmpeg opening the
 * AAC-ELD decoder (a distribution package fails here, not on users). The
 * AirPods' stream following the recordings is tested on a PipeWire of its
 * own, skipped without its tools: package builders don't have them.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/wait.h>

#include "hd_mic.h"
#include "test_wait.h"

/* Soft speech gets the full +24 dB; a frame that would clip lowers the gain
 * at once, never under x1; it comes back slowly */
static void test_gain(void)
{
    g_assert_cmpfloat(hd_mic_next_gain(16, 0.005f), ==, 16);
    g_assert_cmpfloat(hd_mic_next_gain(16, 0), ==, 16);

    float loud = hd_mic_next_gain(16, 0.25f);
    g_assert_cmpfloat_with_epsilon(loud, 2, 1e-6);
    g_assert_cmpfloat(0.25f * loud, <=, 1);
    g_assert_cmpfloat(hd_mic_next_gain(16, 0.9f), ==, 1);

    float gain = loud;
    int frames = 0;
    while (gain < 16 && frames < 1000) {
        gain = hd_mic_next_gain(gain, 0.005f);
        frames++;
    }
    /* 7.5 ms frames: from x2 to x16 in about 1.5 s */
    g_assert_cmpint(frames, >, 150);
    g_assert_cmpint(frames, <, 250);
}

static void test_decoder(void)
{
    g_assert_true(hd_mic_can_decode());
}

typedef struct {
    int starts;
    int stops;
} Sent;

static void on_send(const uint8_t *data, size_t len, void *user_data)
{
    (void)data;
    Sent *sent = user_data;
    if (len == AAP_MIC_START_SIZE)
        sent->starts++;
    else
        sent->stops++;
}

static void on_capture_changed(bool capturing, void *user_data)
{
    (void)capturing;
    (void)user_data;
}

static GPid spawn(const char *const *argv)
{
    GPid pid = 0;
    g_spawn_async(NULL, (char **)argv, NULL,
                  G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
                  G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, &pid, NULL);
    g_assert_cmpint(pid, >, 0);
    return pid;
}

static void stop(GPid pid)
{
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
}

static void run_for(int ms)
{
    gint64 end = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
}

/* What the session manager does: give both nodes their port, link them.
 * In the background: our source answers from this main loop. */
static void link_nodes(const char *option, const char *from, const char *to)
{
    char *script = g_strdup_printf(
        "port() { pw-cli set-param $1 PortConfig \"{ direction: $2, mode: dsp, format: {"
        " mediaType: audio, mediaSubtype: raw, format: F32P, rate: 48000, channels: 1,"
        " position: [ MONO ] } }\"; }\n"
        "for i in $(seq 30); do\n"
        "  port %s Output; port %s Input\n"
        "  pw-link %s %s:capture_MONO %s:input_MONO && exit 0\n"
        "  sleep 0.1\n"
        "done\nexit 1", from, to, option, from, to);
    const char *argv[] = { "sh", "-c", script, NULL };
    GPid pid = spawn(argv);
    int status = 0;
    while (waitpid(pid, &status, WNOHANG) == 0)
        run_for(5);
    g_assert_cmpint(status, ==, 0);
    g_free(script);
}

static GPid record_from_filter(void)
{
    const char *argv[] = { "pw-record", "--channels", "1", "-P", "{ node.name=app }",
                           "/dev/null", NULL };
    GPid pid = spawn(argv);
    link_nodes("", "filter_source", "app");
    return pid;
}

/* A filter (HushMic) stays linked to the source: the AirPods' stream only
 * runs while an application records from the filter */
static void test_idle_filter(void)
{
    const char *tools[] = { "pipewire", "pw-cli", "pw-link", "pw-loopback", "pw-record" };
    for (size_t i = 0; i < G_N_ELEMENTS(tools); i++) {
        char *path = g_find_program_in_path(tools[i]);
        g_free(path);
        if (path == NULL) {
            g_test_skip("no PipeWire tools");
            return;
        }
    }

    /* Before anything connects: never the user's PipeWire */
    char *dir = g_dir_make_tmp("earport-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_setenv("PIPEWIRE_RUNTIME_DIR", dir, TRUE);
    g_setenv("XDG_RUNTIME_DIR", dir, TRUE);
    g_setenv("XDG_CONFIG_HOME", dir, TRUE);
    g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
    g_unsetenv("PIPEWIRE_REMOTE");
    char *socket = g_build_filename(dir, "pipewire-0", NULL);

    const char *server[] = { "pipewire", NULL };
    GPid pipewire = spawn(server);
    WAIT_FOR(g_file_test(socket, G_FILE_TEST_EXISTS));

    Sent sent = { 0 };
    const HdMicCallbacks callbacks = { .send = on_send, .capture_changed = on_capture_changed };
    HdMic *mic = hd_mic_new(&callbacks, &sent);
    g_assert_nonnull(mic);
    hd_mic_set_enabled(mic, true);
    hd_mic_set_connected(mic, true);
    hd_mic_set_ready(mic);

    const char *filter_argv[] = {
        "pw-loopback", "-c", "1", "-m", "[ MONO ]",
        "--capture-props={ node.name=filter_input node.passive=true }",
        "--playback-props={ node.name=filter_source media.class=Audio/Source node.passive=true }",
        NULL };
    GPid filter = spawn(filter_argv);
    link_nodes("-P", "earport_hd_mic", "filter_input");
    run_for(300);
    g_assert_cmpint(sent.starts, ==, 0);

    /* Twice: the filter's link is the same one all along */
    for (int i = 1; i <= 2; i++) {
        GPid app = record_from_filter();
        WAIT_FOR(sent.starts == i);
        g_assert_cmpint(sent.starts, ==, i);
        g_assert_cmpint(sent.stops, ==, i - 1);
        stop(app);
        WAIT_FOR(sent.stops == i);
        g_assert_cmpint(sent.stops, ==, i);
    }
    g_assert_cmpint(sent.starts, ==, 2);

    hd_mic_free(mic);
    stop(filter);
    stop(pipewire);
    const char *rm[] = { "rm", "-rf", dir, NULL };
    waitpid(spawn(rm), NULL, 0);
    g_free(socket);
    g_free(dir);
}

int main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/hd-mic/gain", test_gain);
    g_test_add_func("/hd-mic/decoder", test_decoder);
    g_test_add_func("/hd-mic/idle-filter", test_idle_filter);
    return g_test_run();
}
