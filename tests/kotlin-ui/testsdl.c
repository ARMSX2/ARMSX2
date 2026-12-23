// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// See TestSDL.java. Not linked to SDL: it uses the library the program has loaded.

#include <SDL3/SDL.h>
#include <jni.h>

static SDL_Joystick* s_pad;

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_TestSDL_attachPad(JNIEnv* env, jclass c)
{
	SDL_VirtualJoystickDesc desc;
	SDL_INIT_INTERFACE(&desc);
	desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
	desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	desc.vendor_id = 0x1234;
	desc.product_id = 0x5678;
	desc.name = "Test pad";
	const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
	s_pad = id ? SDL_OpenJoystick(id) : NULL;
	return s_pad != NULL;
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
	SDL_Event ev = {0};
	ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	ev.key.scancode = (SDL_Scancode)scancode;
	ev.key.down = down;
	SDL_PushEvent(&ev);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_text(JNIEnv* env, jclass c, jstring text)
{
	// SDL does not copy the text, so it stays.
	SDL_Event ev = {0};
	ev.type = SDL_EVENT_TEXT_INPUT;
	ev.text.text = (*env)->GetStringUTFChars(env, text, NULL);
	SDL_PushEvent(&ev);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_TestSDL_resize(JNIEnv* env, jclass c, jint w, jint h)
{
	SDL_Event ev = {0};
	ev.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
	ev.window.data1 = w;
	ev.window.data2 = h;
	SDL_PushEvent(&ev);
}
