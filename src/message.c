#include "message.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "log.h"

#define GAME_BASE 0x81000000u

// Queues a message, copying its UTF-16 text, and returns NOT_QUEUED if it couldn't be queued.
typedef uint32_t (*QueueMessage)(void *queue, int type, const uint16_t *text,
                                 const uint16_t *option1, const uint16_t *option2,
                                 void *source, int arg, int player, int prompting, int default_option, int sort_queue,
                                 const uint16_t *option3, const uint16_t *option4, const uint16_t *option5);
#define SERVER_SIDE_NOTIFICATION 18 // EGMT_SERVER_SIDE_NOTIFICATION
#define NOT_QUEUED 0x7FFFFFFF

typedef const uint16_t *(*Translate)(uint32_t key);
#define CLOSE_TEXT_KEY 0xfc6e3b66

#define STACK_NEEDED (16 * 1024)

#define SECOND 1000000ull
// From when the game could first show the message, for the pod to finish appearing
#define DELAY (5 * SECOND)
#define RETRY_DELAY (1 * SECOND)
#define MAX_TRIES 30

static QueueMessage queue_message;
static Translate translate;
static void *volatile *ptr_message_queue; // NULL there until the game has made it

static uint16_t message[96];
static bool pending;
static SceUInt64 next_try;
static int tries;

void set_message(const HookOffsets *offsets, const char *text)
{
    if (offsets->queue_message == 0 || offsets->translate == 0 || offsets->ptr_message_queue == 0)
    {
        PW_PRINTF("Not showing a message: no offsets for this build\n");
        return;
    }
    // Game uses thumb code, low bit set to 1 for its function pointers to call them directly
    queue_message = (QueueMessage)((GAME_BASE + offsets->queue_message) | 1);
    translate = (Translate)((GAME_BASE + offsets->translate) | 1);
    ptr_message_queue = (void *volatile *)(GAME_BASE + offsets->ptr_message_queue);

    size_t i = 0;
    for (; text[i] != '\0' && i < sizeof(message) / sizeof(message[0]) - 1; i++)
        message[i] = (unsigned char)text[i];
    message[i] = 0;
    pending = true;
}

static bool has_stack(void)
{
    SceKernelThreadInfo info;
    sceClibMemset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0)
        return false;
    return (uintptr_t)__builtin_frame_address(0) - (uintptr_t)info.stack >= STACK_NEEDED;
}

static bool show_message(void *queue)
{
    if (!has_stack())
        return false;
    // The same arguments as the game's for the server's notifications (/notification)
    const uint16_t *close = translate(CLOSE_TEXT_KEY);
    return queue_message(queue, SERVER_SIDE_NOTIFICATION, message, NULL, close,
                         NULL, 0, -1, 0, 0, 1, NULL, NULL, NULL) != NOT_QUEUED;
}

void poll_message(void)
{
    if (!pending)
        return;
    void *queue = *ptr_message_queue;
    if (queue == NULL)
        return;

    SceUInt64 now = sceKernelGetProcessTimeWide();
    if (next_try == 0)
        next_try = now + DELAY;
    if (now < next_try)
        return;
    next_try = now + RETRY_DELAY;

    // Not pending while it's being shown, in case the game polls again from in there
    pending = false;
    if (show_message(queue))
        PW_PRINTF("Showed the message\n");
    else if (++tries < MAX_TRIES)
        pending = true;
    else
        PW_PRINTF("The game didn't take the message: giving up\n");
}
