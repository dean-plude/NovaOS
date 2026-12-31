/* ask.h — how store.exe asks the open App Store: it sends the window the
 * text "?PID ADDRESS" (novaui's WM_COPYDATA), and the App Store reads the
 * StoreAsk there in store.exe's memory and writes the answer into it.  So
 * nothing but store.exe itself can have it do something, and a change to a
 * program takes one with at least the App Store's rights. */
#pragma once
#define STORE_ASK_MAGIC 0x6B734153u                /* "SAsk" */
#define STORE_TITLE     "App Store"
typedef struct {
    unsigned magic;
    char cmd[128];                          /* "install 7-Zip", "refresh"... */
    char answer[256];
} StoreAsk;
