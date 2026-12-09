/*
 * Mouse button transitions, one per frame. The UI reads the buttons once a frame, so a quick
 * tap on a trackpad (tap to click) can press and release between two frames and never be
 * seen. The window system's button events are queued here instead and handed to the UI one
 * transition per frame: a tap shows as pressed for one frame and released the next.
 */
#ifndef HEM_IO_CLICK_QUEUE_H
#define HEM_IO_CLICK_QUEUE_H

#define HEM_CLICK_QUEUE_LEN 16

typedef struct HemClickQueue {
    int down;                              /* state the UI was last handed */
    int count;                             /* transitions waiting */
    unsigned char ev[HEM_CLICK_QUEUE_LEN]; /* 1 pressed, 0 released, oldest first */
} HemClickQueue;

void hem_click_queue_init(HemClickQueue *q);

/* A press (down != 0) or release from the window system. Repeats of the last state are
 * ignored; when the queue is full the newest event replaces the last one queued. */
void hem_click_queue_push(HemClickQueue *q, int down);

/* The state to hand the UI this frame: the next queued transition, else the last state. */
int hem_click_queue_next(HemClickQueue *q);

/* Transitions still waiting (the app keeps drawing frames until they are handed out). */
int hem_click_queue_pending(const HemClickQueue *q);

#endif
