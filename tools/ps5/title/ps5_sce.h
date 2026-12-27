#pragma once
// tools/ps5/title/ps5_sce.h: the console's functions called here (no header of the payload SDK declares them)
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int sceUserServiceInitialize(const void*);
int sceUserServiceGetInitialUser(int* user);
int sceUserServiceGetForegroundUser(int* user);
int scePadInit(void);
int scePadOpen(int user, int type, int index, const void*);
int scePadGetHandle(int user, int type, int index);
int scePadReadState(int handle, void* data);
int scePadSetVibrationMode(int handle, int mode);
int scePadSetVibration(int handle, const void* motors);
int scePadClose(int handle);
int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned frames, unsigned rate, unsigned format);
int sceAudioOutOutput(int handle, const void* samples);
int sceAudioOutSetVolume(int handle, int channels, const int* volumes);
int sceAudioOutClose(int handle);
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char* path, const char* const* argv);
#ifdef __cplusplus
}
#endif
