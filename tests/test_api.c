// API behaviour tests for LucidOSD. These check the documented return codes
// and lifecycle rules, and must pass on every platform backend. A display is
// required (e.g. Xvfb on Linux).

#include "lucidosd.h"
#include <pthread.h>
#include <stdio.h>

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

static void test_uninitialized(void)
{
    CHECK_EQ(lucidosd_text("hello", OSD_TOP_CENTER, 0), -1);
    CHECK_EQ(lucidosd_cleanup(), -1);
}

static void test_init_validation(void)
{
    CHECK_EQ(lucidosd_init(k_color, NULL, 20.0), -2);
    CHECK_EQ(lucidosd_init(k_color, "Monaco", 0.0), -3);
    CHECK_EQ(lucidosd_init(k_color, "Monaco", -5.0), -3);
    // Failed inits must not leave the library initialized
    CHECK_EQ(lucidosd_cleanup(), -1);
}

static void test_lifecycle(void)
{
    CHECK_EQ(lucidosd_init(k_color, "Monaco", 32.0), 0);
    CHECK_EQ(lucidosd_init(k_color, "Monaco", 32.0), -1);

    CHECK_EQ(lucidosd_text(NULL, OSD_TOP_CENTER, 0), -2);
    CHECK_EQ(lucidosd_text("\xff\xfe invalid", OSD_TOP_CENTER, 0), -3);

    for (int pos = OSD_TOP_LEFT; pos <= OSD_BOTTOM_RIGHT; pos++) {
        CHECK_EQ(lucidosd_text("Position", (lucidosd_position_t)pos, 0), 0);
    }
    // Out of range positions fall back to the centre
    CHECK_EQ(lucidosd_text("Fallback", (lucidosd_position_t)99, 0), 0);
    CHECK_EQ(lucidosd_text("", OSD_MIDDLE_CENTER, 0), 0);
    CHECK_EQ(lucidosd_text("Line one\nLine two", OSD_MIDDLE_CENTER, 0), 0);
    CHECK_EQ(lucidosd_text("Unicode: \xc3\xa9\xe2\x82\xac", OSD_TOP_LEFT, 0),
             0);

    CHECK_EQ(lucidosd_cleanup(), 0);
    CHECK_EQ(lucidosd_cleanup(), -1);
    CHECK_EQ(lucidosd_text("after cleanup", OSD_TOP_CENTER, 0), -1);
}

static void test_reinit(void)
{
    // An unknown font falls back to a default monospace font
    CHECK_EQ(lucidosd_init(k_color, "NoSuchFontLucidOSD", 24.0), 0);
    CHECK_EQ(lucidosd_text("Re-initialized", OSD_BOTTOM_CENTER, 0), 0);
    CHECK_EQ(lucidosd_cleanup(), 0);
}

#define THREAD_COUNT 4
#define CALLS_PER_THREAD 25

static void *thread_spam(void *arg)
{
    intptr_t id = (intptr_t)arg;
    intptr_t failures = 0;
    for (int i = 0; i < CALLS_PER_THREAD; i++) {
        char text[32];
        snprintf(text, sizeof(text), "Thread %d: %d", (int)id, i);
        if (lucidosd_text(text, (lucidosd_position_t)(i % 9), 0) != 0) {
            failures++;
        }
    }
    return (void *)failures;
}

static void test_threads(void)
{
    // lucidosd_text may be called from any thread, concurrently with the
    // main thread
    CHECK_EQ(lucidosd_init(k_color, "Monaco", 24.0), 0);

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
        if (lucidosd_text("Main thread", (lucidosd_position_t)(i % 9), 0)) {
            failures++;
        }
    }
    for (int i = 0; i < started; i++) {
        void *result;
        pthread_join(threads[i], &result);
        failures += (int)(intptr_t)result;
    }
    CHECK_EQ(failures, 0);
    CHECK_EQ(lucidosd_cleanup(), 0);
}

int main(void)
{
    test_uninitialized();
    test_init_validation();
    test_lifecycle();
    test_reinit();
    test_threads();

    printf("1..%d\n", g_count);
    if (g_failures) {
        printf("# %d of %d checks failed\n", g_failures, g_count);
        return 1;
    }
    printf("# all %d checks passed\n", g_count);
    return 0;
}
