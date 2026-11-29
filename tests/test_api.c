// API behaviour tests for LucidOSD. These check the documented return codes
// and lifecycle rules, and must pass on every platform backend. A display is
// required (e.g. Xvfb on Linux).

#include "lucidosd.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
static void sleep_ms(int ms)
{
    Sleep((DWORD)ms);
}
#else
#include <time.h>
static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}
#endif

static int g_failures = 0;
static int g_count = 0;

#define CHECK_EQ(expr, expected)                                             \
    do {                                                                     \
        int got_ = (expr);                                                   \
        g_count++;                                                           \
        if (got_ != (expected)) {                                            \
            g_failures++;                                                    \
            printf("not ok %d - %s == %d (got %d) [line %d]\n", g_count,     \
                   #expr, (expected), got_, __LINE__);                       \
        } else {                                                             \
            printf("ok %d - %s == %d\n", g_count, #expr, (expected));        \
        }                                                                    \
        fflush(stdout);                                                      \
    } while (0)

static const uint32_t k_color = 0x00FF00C0;

static void test_null_handle(void)
{
    CHECK_EQ(lucidosd_create(NULL, k_color, "Monaco", 20.0),
             LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_text(NULL, "hello", OSD_TOP_CENTER, 0),
             LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_set_color(NULL, k_color), LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_set_font(NULL, "Monaco", 20.0),
             LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_set_offset(NULL, 10, 10), LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_set_monitor(NULL, 0), LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_monitor_count(NULL), LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_bar(NULL, "Volume", 0.5, OSD_TOP_CENTER, 0),
             LUCIDOSD_ERROR_NULL_OSD);
    CHECK_EQ(lucidosd_destroy(NULL), LUCIDOSD_ERROR_NULL_OSD);
}

static void test_create_validation(void)
{
    lucidosd_t *osd = (lucidosd_t *)&osd; // Must be reset on failure
    CHECK_EQ(lucidosd_create(&osd, k_color, NULL, 20.0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(osd == NULL, 1);
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 0.0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", -5.0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(osd == NULL, 1);
}

static void test_text(void)
{
    lucidosd_t *osd = NULL;
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 32.0), 0);

    CHECK_EQ(lucidosd_text(osd, NULL, OSD_TOP_CENTER, 0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_text(osd, "\xff\xfe invalid", OSD_TOP_CENTER, 0),
             LUCIDOSD_ERROR_INVALID_UTF8);

    for (int pos = OSD_TOP_LEFT; pos <= OSD_BOTTOM_RIGHT; pos++) {
        CHECK_EQ(lucidosd_text(osd, "Position", (lucidosd_position_t)pos, 0),
                 0);
    }
    // Out of range positions fall back to the centre
    CHECK_EQ(lucidosd_text(osd, "Fallback", (lucidosd_position_t)99, 0), 0);
    CHECK_EQ(lucidosd_text(osd, "", OSD_MIDDLE_CENTER, 0), 0);
    CHECK_EQ(lucidosd_text(osd, "Line one\nLine two", OSD_MIDDLE_CENTER, 0),
             0);
    CHECK_EQ(
        lucidosd_text(osd, "Unicode: \xc3\xa9\xe2\x82\xac", OSD_TOP_LEFT, 0),
        0);

    CHECK_EQ(lucidosd_destroy(osd), 0);
}

static void test_appearance(void)
{
    lucidosd_t *osd = NULL;
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 32.0), 0);

    // Before anything is shown
    CHECK_EQ(lucidosd_set_color(osd, 0xFF0000FF), 0);
    CHECK_EQ(lucidosd_set_font(osd, "Monaco", 24.0), 0);
    CHECK_EQ(lucidosd_set_offset(osd, 0, 0), 0);

    // While text is shown: it is drawn again
    CHECK_EQ(lucidosd_text(osd, "Appearance", OSD_BOTTOM_RIGHT, 0), 0);
    CHECK_EQ(lucidosd_set_color(osd, 0x0000FF80), 0);
    CHECK_EQ(lucidosd_set_font(osd, "NoSuchFontLucidOSD", 40.0), 0);
    CHECK_EQ(lucidosd_set_offset(osd, 200, 100), 0);

    CHECK_EQ(lucidosd_set_font(osd, NULL, 20.0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_set_font(osd, "Monaco", 0.0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_set_offset(osd, -1, 0),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_set_offset(osd, 0, -1),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);

    CHECK_EQ(lucidosd_destroy(osd), 0);
}

static void test_monitor(void)
{
    lucidosd_t *osd = NULL;
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 32.0), 0);
    int count = lucidosd_monitor_count(osd);
    CHECK_EQ(count >= 1, 1);

    // Before anything is shown
    CHECK_EQ(lucidosd_set_monitor(osd, LUCIDOSD_MONITOR_POINTER), 0);
    CHECK_EQ(lucidosd_text(osd, "Monitor", OSD_TOP_LEFT, 0), 0);
    // While text is shown: it moves
    CHECK_EQ(lucidosd_set_monitor(osd, count - 1), 0);
    CHECK_EQ(lucidosd_set_monitor(osd, 0), 0);
    // No such monitor: the primary monitor is used
    CHECK_EQ(lucidosd_set_monitor(osd, count + 5), 0);
    CHECK_EQ(lucidosd_text(osd, "Primary", OSD_TOP_LEFT, 0), 0);
    CHECK_EQ(lucidosd_set_monitor(osd, LUCIDOSD_MONITOR_PRIMARY), 0);

    CHECK_EQ(lucidosd_set_monitor(osd, LUCIDOSD_MONITOR_POINTER - 1),
             LUCIDOSD_ERROR_INVALID_ARGUMENT);
    CHECK_EQ(lucidosd_destroy(osd), 0);
}

static void test_bar(void)
{
    lucidosd_t *osd = NULL;
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 32.0), 0);

    CHECK_EQ(lucidosd_bar(osd, "Volume", 0.5, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, NULL, 0.0, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, "", 1.0, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, "Two\nlines", 0.7, OSD_MIDDLE_LEFT, 0), 0);
    // Values out of range are clamped
    CHECK_EQ(lucidosd_bar(osd, "Over", 7.5, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, "Under", -1.0, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, "NaN", NAN, OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_bar(osd, "\xff\xfe invalid", 0.5, OSD_TOP_LEFT, 0),
             LUCIDOSD_ERROR_INVALID_UTF8);

    // The bar is drawn again after a change
    CHECK_EQ(lucidosd_set_color(osd, 0xFF0000FF), 0);
    CHECK_EQ(lucidosd_set_font(osd, "Monaco", 20.0), 0);
    CHECK_EQ(lucidosd_set_offset(osd, 10, 10), 0);

    // With a timeout, then text again
    CHECK_EQ(lucidosd_bar(osd, "Short", 0.3, OSD_TOP_LEFT, 100), 0);
    sleep_ms(300);
    CHECK_EQ(lucidosd_text(osd, "Text again", OSD_TOP_LEFT, 0), 0);
    CHECK_EQ(lucidosd_destroy(osd), 0);
}

static void test_timeout(void)
{
    lucidosd_t *osd = NULL;
    CHECK_EQ(lucidosd_create(&osd, k_color, "Monaco", 32.0), 0);

    // Expires; the OSD can then show text again
    CHECK_EQ(lucidosd_text(osd, "Short", OSD_TOP_LEFT, 100), 0);
    sleep_ms(300);
    CHECK_EQ(lucidosd_set_color(osd, 0xFF0000FF), 0); // While hidden
    CHECK_EQ(lucidosd_text(osd, "Again", OSD_TOP_LEFT, 100), 0);
    // New text replaces the timeout: 0 keeps it on the screen
    CHECK_EQ(lucidosd_text(osd, "Stays", OSD_TOP_LEFT, 0), 0);
    sleep_ms(300);
    CHECK_EQ(lucidosd_set_offset(osd, 10, 10), 0);
    // Negative durations are the same as 0
    CHECK_EQ(lucidosd_text(osd, "Negative", OSD_TOP_LEFT, -5), 0);

    // Destroy with a timeout still pending
    CHECK_EQ(lucidosd_text(osd, "Pending", OSD_TOP_LEFT, 10000), 0);
    CHECK_EQ(lucidosd_destroy(osd), 0);
    sleep_ms(100);
}

static void test_multiple(void)
{
    lucidosd_t *a = NULL, *b = NULL;
    CHECK_EQ(lucidosd_create(&a, k_color, "Monaco", 32.0), 0);
    CHECK_EQ(lucidosd_create(&b, 0xFF0000FF, "Monaco", 24.0), 0);
    CHECK_EQ(a != NULL && b != NULL && a != b, 1);

    CHECK_EQ(lucidosd_text(a, "First", OSD_TOP_LEFT, 0), 0);
    CHECK_EQ(lucidosd_text(b, "Second", OSD_BOTTOM_RIGHT, 200), 0);
    CHECK_EQ(lucidosd_set_color(a, 0xFFFFFFFF), 0);
    sleep_ms(300);

    // Destroying one leaves the other working
    CHECK_EQ(lucidosd_destroy(a), 0);
    CHECK_EQ(lucidosd_text(b, "Still here", OSD_MIDDLE_CENTER, 0), 0);
    CHECK_EQ(lucidosd_destroy(b), 0);

    // An unknown font falls back to a default monospace font
    CHECK_EQ(lucidosd_create(&a, k_color, "NoSuchFontLucidOSD", 24.0), 0);
    CHECK_EQ(lucidosd_text(a, "Created again", OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_destroy(a), 0);
}

#define THREAD_COUNT 4
#define CALLS_PER_THREAD 25

static lucidosd_t *g_shared[2];

static void *thread_spam(void *arg)
{
    intptr_t id = (intptr_t)arg;
    intptr_t failures = 0;
    for (int i = 0; i < CALLS_PER_THREAD; i++) {
        lucidosd_t *osd = g_shared[(id + i) % 2];
        char text[32];
        snprintf(text, sizeof(text), "Thread %d: %d", (int)id, i);
        if (lucidosd_text(osd, text, (lucidosd_position_t)(i % 9),
                          i % 3 ? 0 : 50) != 0) {
            failures++;
        }
        if (i % 5 == 0 && (lucidosd_set_color(osd, 0xFFFF00FF) != 0 ||
                           lucidosd_set_offset(osd, i, i) != 0 ||
                           lucidosd_set_monitor(
                               osd, i % 2 ? LUCIDOSD_MONITOR_POINTER
                                          : LUCIDOSD_MONITOR_PRIMARY) != 0 ||
                           lucidosd_monitor_count(osd) < 1)) {
            failures++;
        }
    }
    return (void *)failures;
}

static void test_threads(void)
{
    // All functions but create and destroy may be called from any thread,
    // concurrently with the main thread, for any OSD
    CHECK_EQ(lucidosd_create(&g_shared[0], k_color, "Monaco", 24.0), 0);
    CHECK_EQ(lucidosd_create(&g_shared[1], k_color, "Monaco", 32.0), 0);

    pthread_t threads[THREAD_COUNT];
    int started = 0;
    for (intptr_t i = 0; i < THREAD_COUNT; i++) {
        if (pthread_create(&threads[i], NULL, thread_spam, (void *)i) == 0) {
            started++;
        }
    }
    CHECK_EQ(started, THREAD_COUNT);

    int failures = 0;
    for (int i = 0; i < CALLS_PER_THREAD; i++) {
        if (lucidosd_text(g_shared[i % 2], "Main thread",
                          (lucidosd_position_t)(i % 9), 0)) {
            failures++;
        }
        if (lucidosd_set_font(g_shared[i % 2], "Monaco", 20.0 + i)) {
            failures++;
        }
    }
    for (int i = 0; i < started; i++) {
        void *result;
        pthread_join(threads[i], &result);
        failures += (int)(intptr_t)result;
    }
    CHECK_EQ(failures, 0);
    CHECK_EQ(lucidosd_destroy(g_shared[0]), 0);
    CHECK_EQ(lucidosd_destroy(g_shared[1]), 0);
}

int main(void)
{
    test_null_handle();
    test_create_validation();
    test_text();
    test_appearance();
    test_monitor();
    test_bar();
    test_timeout();
    test_multiple();
    test_threads();

    printf("1..%d\n", g_count);
    if (g_failures) {
        printf("# %d of %d checks failed\n", g_failures, g_count);
        return 1;
    }
    printf("# all %d checks passed\n", g_count);
    return 0;
}
