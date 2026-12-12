#ifndef GAME_TEST_FREERTOS_H
#define GAME_TEST_FREERTOS_H
/* The test drives both mailbox sides serially. */
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#endif
