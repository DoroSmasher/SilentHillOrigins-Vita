/* The game's ease curve as Vita C (ease.c). No PSP dependency. */
#ifndef NATIVE_EASE_H
#define NATIVE_EASE_H
float native_ease(float t, float in, float out);
int native_ease_selftest(void);
extern unsigned long long native_ease_calls;
#endif
