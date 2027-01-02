// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// See TestSDL.java. Not linked to SDL: it uses the library the program has loaded.
//
// With LD_PRELOAD it also works before Java runs: once the file "guide" appears in XDG_RUNTIME_DIR, it attaches the
// controller and presses its guide button.

#include <SDL3/SDL.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static SDL_Joystick* s_pad;

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_TestSDL_attachPad(JNIEnv* env, jclass c)
{
	SDL_VirtualJoystickDesc desc;
	SDL_INIT_INTERFACE(&desc);
	desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
	desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	// SDL identifies this as a Switch Pro controller with A on the right.
	desc.vendor_id = 0x057e;
	desc.product_id = 0x2009;
	desc.name = "Test pad";
	const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
	s_pad = id ? SDL_OpenJoystick(id) : NULL;
	return s_pad != NULL;
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_TestSDL_detachPad(JNIEnv* env, jclass c)
{
	if (!s_pad || !SDL_DetachVirtualJoystick(SDL_GetJoystickID(s_pad)))
		return JNI_FALSE;
	SDL_CloseJoystick(s_pad);
	s_pad = NULL;
	return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_button(JNIEnv* env, jclass c, jint button, jboolean down)
{
	SDL_SetJoystickVirtualButton(s_pad, button, down);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_axis(JNIEnv* env, jclass c, jint axis, jint value)
{
	SDL_SetJoystickVirtualAxis(s_pad, axis, (Sint16)value);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_key(JNIEnv* env, jclass c, jint scancode, jboolean down)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	ev.key.scancode = (SDL_Scancode)scancode;
	ev.key.down = down;
	SDL_PushEvent(&ev);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_text(JNIEnv* env, jclass c, jstring text)
{
	// SDL does not copy the text, so it stays.
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = SDL_EVENT_TEXT_INPUT;
	ev.text.text = (*env)->GetStringUTFChars(env, text, NULL);
	SDL_PushEvent(&ev);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_focus(JNIEnv* env, jclass c, jboolean gained)
{
	SDL_Event ev = {0};
	ev.type = gained ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
	SDL_PushEvent(&ev);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_mouse(JNIEnv* env, jclass c, jint type, jfloat x, jfloat y, jfloat delta)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	if (type == SDL_EVENT_MOUSE_MOTION)
	{
		ev.motion.x = x;
		ev.motion.y = y;
		ev.motion.xrel = delta;
	}
	else if (type == SDL_EVENT_MOUSE_WHEEL)
	{
		ev.wheel.mouse_x = x;
		ev.wheel.mouse_y = y;
		ev.wheel.y = delta;
	}
	else
	{
		ev.button.x = x;
		ev.button.y = y;
		ev.button.button = SDL_BUTTON_LEFT;
		ev.button.down = (type == SDL_EVENT_MOUSE_BUTTON_DOWN);
	}
	SDL_PushEvent(&ev);
}

static void* guide_thread(void* arg)
{
	char path[256];
	snprintf(path, sizeof(path), "%s/guide", getenv("XDG_RUNTIME_DIR"));
	while (access(path, F_OK) != 0)
		usleep(50000);
	Java_com_armsx2_linux_TestSDL_attachPad(NULL, NULL);
	sleep(1);
	SDL_SetJoystickVirtualButton(s_pad, SDL_GAMEPAD_BUTTON_GUIDE, true);
	usleep(200000);
	SDL_SetJoystickVirtualButton(s_pad, SDL_GAMEPAD_BUTTON_GUIDE, false);
	return NULL;
}

__attribute__((constructor)) static void start(void)
{
	const char* preload = getenv("LD_PRELOAD");
	pthread_t thread;
	if (preload && strstr(preload, "testsdl") && pthread_create(&thread, NULL, guide_thread, NULL) == 0)
		pthread_detach(thread);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_resize(JNIEnv* env, jclass c, jint w, jint h)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
	ev.window.data1 = w;
	ev.window.data2 = h;
	SDL_PushEvent(&ev);
}
