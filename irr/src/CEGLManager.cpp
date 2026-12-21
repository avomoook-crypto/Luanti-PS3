// Copyright (C) 2013 Patryk Nadrowski
// This file is part of the "Irrlicht Engine".
// For conditions of distribution and use, see copyright notice in Irrlicht.h

#include "CEGLManager.h"
#include <cstdio>

#ifdef _IRR_COMPILE_WITH_EGL_MANAGER_

#include "irrString.h"
#include "irrArray.h"
#include "os.h"

#if defined(_IRR_PS3_PLATFORM_)
extern void ps3_boot_mark(const char *message);
#define EGL_PS3_BOOT_MARK(message) ps3_boot_mark(message)
#else
#define EGL_PS3_BOOT_MARK(message) ((void)0)
#endif

namespace video
{

#ifdef _IRR_PS3_PLATFORM_
static unsigned int ps3ProcLookupCount = 0;
static unsigned int ps3ProcNullCount = 0;
static char ps3ProcMissingNames[8][96] = {{0}};
static unsigned int ps3ProcMissingStored = 0;

void irrPs3ReportProcLookupStats()
{
	char marker[160];
	std::snprintf(marker, sizeof(marker),
		"PGL lookup summary: total=%u null=%u first_missing=%u",
		ps3ProcLookupCount, ps3ProcNullCount, ps3ProcMissingStored);
	EGL_PS3_BOOT_MARK(marker);
	for (unsigned int i = 0; i < ps3ProcMissingStored; ++i) {
		std::snprintf(marker, sizeof(marker), "PGL missing #%u: %.90s",
			i + 1, ps3ProcMissingNames[i]);
		EGL_PS3_BOOT_MARK(marker);
	}
}
#endif

CEGLManager::CEGLManager() :
		IContextManager(), EglWindow(0), EglDisplay(EGL_NO_DISPLAY),
		EglSurface(EGL_NO_SURFACE), EglContext(EGL_NO_CONTEXT), EglConfig(0), MajorVersion(0), MinorVersion(0)
{}

CEGLManager::~CEGLManager()
{
	destroyContext();
	destroySurface();
	terminate();
}

bool CEGLManager::initialize(const SIrrlichtCreationParameters &params, const SExposedVideoData &data)
{
	EGL_PS3_BOOT_MARK("E1 EGL initialize entered");
	// RSXGL must initialize GCM before querying the GameOS video mode.
	// The build-time RSXGL patch enforces this order in eglInitialize().
	// store new data
	Params = params;
	Data = data;

	if (EglWindow != 0 && EglDisplay != EGL_NO_DISPLAY)
		return true;

		// Window is depend on platform.
#if defined(_IRR_EMSCRIPTEN_PLATFORM_) || defined(_IRR_PS3_PLATFORM_)
	// Emscripten and the PS3 RSXGL backend use EGL's default display and
	// do not expose a native window handle through Irrlicht.
	EglWindow = 0;
	EglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
#endif

	// We must check if EGL display is valid.
	if (EglDisplay == EGL_NO_DISPLAY) {
		EGL_PS3_BOOT_MARK("E2 EGL display acquisition failed");
		os::Printer::log("Could not get EGL display.");
		terminate();
		return false;
	}

	EGL_PS3_BOOT_MARK("E2 EGL display acquired");
	// Initialize EGL here.
	if (!eglInitialize(EglDisplay, &MajorVersion, &MinorVersion)) {
		os::Printer::log("Could not initialize EGL display.");

		EglDisplay = EGL_NO_DISPLAY;
		terminate();
		return false;
	} else
		os::Printer::log("EGL version", core::stringc(MajorVersion + (MinorVersion * 0.1f)).c_str());
	EGL_PS3_BOOT_MARK("E3 EGL display initialized");

	return true;
}

void CEGLManager::terminate()
{
	if (EglWindow == 0 && EglDisplay == EGL_NO_DISPLAY)
		return;

	if (EglDisplay != EGL_NO_DISPLAY) {
		// We should unbind current EGL context before terminate EGL.
		eglMakeCurrent(EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

		eglTerminate(EglDisplay);
		EglDisplay = EGL_NO_DISPLAY;
	}

	MajorVersion = 0;
	MinorVersion = 0;
}

bool CEGLManager::generateSurface()
{
	EGL_PS3_BOOT_MARK("E4 EGL surface creation entered");
	if (EglDisplay == EGL_NO_DISPLAY)
		return false;

	if (EglSurface != EGL_NO_SURFACE)
		return true;

		// We should assign new WindowID on platforms, where WindowID may change at runtime,
		// at this time only Android support this feature.
		// this needs an update method instead!

#if defined(_IRR_EMSCRIPTEN_PLATFORM_)
	// eglChooseConfig is currently only implemented as stub in emscripten (version 1.37.22 at point of writing)
	// But the other solution would also be fine as it also only generates a single context so there is not much to choose from.
	EglConfig = chooseConfig(ECS_IRR_CHOOSE);
#else
	EglConfig = chooseConfig(ECS_EGL_CHOOSE_FIRST_LOWER_EXPECTATIONS);
#endif
	EGL_PS3_BOOT_MARK("E5 EGL config selection complete");

	if (EglConfig == 0) {
		os::Printer::log("Could not get config for EGL display.");
		return false;
	}

	// Now we are able to create EGL surface.
	EGL_PS3_BOOT_MARK("E6 before eglCreateWindowSurface");
	EglSurface = eglCreateWindowSurface(EglDisplay, EglConfig, EglWindow, 0);

	if (EGL_NO_SURFACE == EglSurface)
		EglSurface = eglCreateWindowSurface(EglDisplay, EglConfig, 0, 0);

	if (EGL_NO_SURFACE == EglSurface) {
		os::Printer::log("Could not create EGL surface.", ELL_ERROR);
		return false;
	}

	EGL_PS3_BOOT_MARK("E7 EGL window surface created");
	// RSXGL does not export eglSwapInterval; PS3 presentation is paced by RSX.
#if !defined(_IRR_PS3_PLATFORM_)
	if (Params.Vsync)
		eglSwapInterval(EglDisplay, 1);
#endif

	return true;
}

EGLConfig CEGLManager::chooseConfig(EConfigStyle confStyle)
{
	EGLConfig configResult = 0;

	// Find proper OpenGL BIT.
	EGLint eglOpenGLBIT = 0;
	switch (Params.DriverType) {
	case EDT_OGLES2:
	case EDT_WEBGL1:
		eglOpenGLBIT = EGL_OPENGL_ES2_BIT;
		break;
	case EDT_OPENGL:
	case EDT_OPENGL3:
		eglOpenGLBIT = EGL_OPENGL_BIT;
		break;
	default:
		break;
	}

	if (confStyle == ECS_EGL_CHOOSE_FIRST_LOWER_EXPECTATIONS) {
		EGLint Attribs[] = {
				EGL_RED_SIZE, 8,
				EGL_GREEN_SIZE, 8,
				EGL_BLUE_SIZE, 8,
				EGL_ALPHA_SIZE, Params.WithAlphaChannel ? 1 : 0,
				EGL_BUFFER_SIZE, Params.Bits,
				EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
				EGL_DEPTH_SIZE, Params.ZBufferBits,
				EGL_STENCIL_SIZE, Params.Stencilbuffer,
				EGL_SAMPLE_BUFFERS, Params.AntiAlias ? 1 : 0,
				EGL_SAMPLES, Params.AntiAlias,
#ifdef EGL_VERSION_1_3
				EGL_RENDERABLE_TYPE, eglOpenGLBIT,
#endif
				EGL_NONE, 0,
			};

		EGLint numConfigs = 0;
		u32 steps = 5;

		// Choose the best EGL config.
		// TODO: We should also have a confStyle ECS_EGL_CHOOSE_CLOSEST
		//       which doesn't take first result of eglChooseConfigs,
		//       but the closest to requested parameters. eglChooseConfigs
		//       can return more than 1 result and first one might have
		//       "better" values than requested (more bits per pixel etc).
		//       So this returns the config which can do most, not the
		//       config which is closest to the requested parameters.
		//
		while (!eglChooseConfig(EglDisplay, Attribs, &configResult, 1, &numConfigs) || !numConfigs) {
			switch (steps) {
			case 5:                  // samples
				if (Attribs[19] > 2) // Params.AntiAlias
					--Attribs[19];
				else {
					Attribs[17] = 0; // Params.Stencilbuffer
					Attribs[19] = 0; // Params.AntiAlias
					--steps;
				}
				break;
			case 4:             // alpha
				if (Attribs[7]) { // Params.WithAlphaChannel
					Attribs[7] = 0;

					if (Params.AntiAlias) {
						Attribs[17] = 1;
						Attribs[19] = Params.AntiAlias;
						steps = 5;
					}
				} else
					--steps;
				break;
			case 3:              // stencil
				if (Attribs[15]) { // Params.Stencilbuffer
					Attribs[15] = 0;

					if (Params.AntiAlias) {
						Attribs[17] = 1;
						Attribs[19] = Params.AntiAlias;
						steps = 5;
					}
				} else
					--steps;
				break;
			case 2:                   // depth size
				if (Attribs[13] > 16) { // Params.ZBufferBits
					Attribs[13] -= 8;
				} else
					--steps;
				break;
			case 1:                  // buffer size
				if (Attribs[9] > 16) { // Params.Bits
					Attribs[9] -= 8;
				} else
					--steps;
				break;
			default:
				return 0;
			}
		}

		if (Params.AntiAlias && !Attribs[17])
			os::Printer::log("No multisampling.");

		if (Params.WithAlphaChannel && !Attribs[7])
			os::Printer::log("No alpha.");

		if (Params.Stencilbuffer && !Attribs[15])
			os::Printer::log("No stencil buffer.");

		if (Params.ZBufferBits > Attribs[13])
			os::Printer::log("No full depth buffer.");

		if (Params.Bits > Attribs[9])
			os::Printer::log("No full color buffer.");
	} else if (confStyle == ECS_IRR_CHOOSE) {
		// find number of available configs
		EGLint numConfigs;
		if (eglGetConfigs(EglDisplay, NULL, 0, &numConfigs) == EGL_FALSE) {
			testEGLError();
			return 0;
		}

		if (numConfigs <= 0)
			return 0;

		// Get all available configs.
		EGLConfig *configs = new EGLConfig[numConfigs];
		if (eglGetConfigs(EglDisplay, configs, numConfigs, &numConfigs) == EGL_FALSE) {
			testEGLError();
			return 0;
		}

		// Find the best one.
		core::array<SConfigRating> ratings((u32)numConfigs);
		for (u32 i = 0; i < (u32)numConfigs; ++i) {
			SConfigRating r;
			r.config = configs[i];
			r.rating = rateConfig(r.config, eglOpenGLBIT);

			if (r.rating >= 0)
				ratings.push_back(r);
		}

		if (ratings.size() > 0) {
			ratings.sort();
			configResult = ratings[0].config;

			if (ratings[0].rating != 0) {
				// This is just to print some log info (it also rates again while doing that, but rating is cheap enough, so that doesn't matter here).
				rateConfig(ratings[0].config, eglOpenGLBIT, true);
			}
		}

		delete[] configs;
	}

	return configResult;
}

s32 CEGLManager::rateConfig(EGLConfig config, EGLint eglOpenGLBIT, bool log)
{
	// some values must be there or we ignore the config
#ifdef EGL_VERSION_1_3
	EGLint attribRenderableType = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_RENDERABLE_TYPE, &attribRenderableType);
	if (attribRenderableType != eglOpenGLBIT) {
		if (log)
			os::Printer::log("EGL_RENDERABLE_TYPE != eglOpenGLBIT");
		return -1;
	}
#endif
	EGLint attribSurfaceType = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_SURFACE_TYPE, &attribSurfaceType);
	if (attribSurfaceType != EGL_WINDOW_BIT) {
		if (log)
			os::Printer::log("EGL_SURFACE_TYPE!= EGL_WINDOW_BIT");
		return -1;
	}

	// Generally we give a really bad rating if attributes are worse than requested
	// We give a slight worse rating if attributes are not exact as requested
	// And we use some priorities which might make sense (but not really fine-tuned,
	// so if you think other priorities would be better don't worry about changing the values.
	int rating = 0;

	EGLint attribBufferSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_BUFFER_SIZE, &attribBufferSize);
	if (attribBufferSize < Params.Bits) {
		if (log)
			os::Printer::log("No full color buffer.");
		rating += 100;
	}
	if (attribBufferSize > Params.Bits) {
		if (log)
			os::Printer::log("Larger color buffer.", ELL_DEBUG);
		++rating;
	}

	EGLint attribRedSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_RED_SIZE, &attribRedSize);
	if (attribRedSize < 5 && Params.Bits >= 4)
		rating += 100;
	else if (attribRedSize < 8 && Params.Bits >= 24)
		rating += 10;
	else if (attribRedSize >= 8 && Params.Bits < 24)
		rating++;
	EGLint attribGreenSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_GREEN_SIZE, &attribGreenSize);
	if (attribGreenSize < 5 && Params.Bits >= 4)
		rating += 100;
	else if (attribGreenSize < 8 && Params.Bits >= 24)
		rating += 10;
	else if (attribGreenSize >= 8 && Params.Bits < 24)
		rating++;
	EGLint attribBlueSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_BLUE_SIZE, &attribBlueSize);
	if (attribBlueSize < 5 && Params.Bits >= 4)
		rating += 100;
	else if (attribBlueSize < 8 && Params.Bits >= 24)
		rating += 10;
	else if (attribBlueSize >= 8 && Params.Bits < 24)
		rating++;

	EGLint attribAlphaSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_ALPHA_SIZE, &attribAlphaSize);
	if (Params.WithAlphaChannel && attribAlphaSize == 0) {
		if (log)
			os::Printer::log("No alpha.");
		rating += 10;
	} else if (!Params.WithAlphaChannel && attribAlphaSize > 0) {
		if (log)
			os::Printer::log("Got alpha (unrequested).", ELL_DEBUG);
		rating++;
	}

	EGLint attribStencilSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_STENCIL_SIZE, &attribStencilSize);
	if (Params.Stencilbuffer && attribStencilSize == 0) {
		if (log)
			os::Printer::log("No stencil buffer.");
		rating += 10;
	} else if (!Params.Stencilbuffer && attribStencilSize > 0) {
		if (log)
			os::Printer::log("Got a stencil buffer (unrequested).", ELL_DEBUG);
		rating++;
	}

	EGLint attribDepthSize = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_DEPTH_SIZE, &attribDepthSize);
	if (attribDepthSize < Params.ZBufferBits) {
		if (log) {
			if (attribDepthSize > 0)
				os::Printer::log("No full depth buffer.");
			else
				os::Printer::log("No depth buffer.");
		}
		rating += 50;
	} else if (attribDepthSize != Params.ZBufferBits) {
		if (log) {
			if (Params.ZBufferBits == 0)
				os::Printer::log("Got a depth buffer (unrequested).", ELL_DEBUG);
			else
				os::Printer::log("Got a larger depth buffer.", ELL_DEBUG);
		}
		rating++;
	}

	EGLint attribSampleBuffers = 0, attribSamples = 0;
	eglGetConfigAttrib(EglDisplay, config, EGL_SAMPLE_BUFFERS, &attribSampleBuffers);
	eglGetConfigAttrib(EglDisplay, config, EGL_SAMPLES, &attribSamples);
	if (Params.AntiAlias && attribSampleBuffers == 0) {
		if (log)
			os::Printer::log("No multisampling.");
		rating += 20;
	} else if (Params.AntiAlias && attribSampleBuffers && attribSamples < Params.AntiAlias) {
		if (log)
			os::Printer::log("Multisampling with less samples than requested.", ELL_DEBUG);
		rating += 10;
	} else if (Params.AntiAlias && attribSampleBuffers && attribSamples > Params.AntiAlias) {
		if (log)
			os::Printer::log("Multisampling with more samples than requested.", ELL_DEBUG);
		rating += 5;
	} else if (!Params.AntiAlias && attribSampleBuffers > 0) {
		if (log)
			os::Printer::log("Got multisampling (unrequested).", ELL_DEBUG);
		rating += 3;
	}

	return rating;
}

void CEGLManager::destroySurface()
{
	if (EglSurface == EGL_NO_SURFACE)
		return;

	// We should unbind current EGL context before destroy EGL surface.
	eglMakeCurrent(EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

	eglDestroySurface(EglDisplay, EglSurface);
	EglSurface = EGL_NO_SURFACE;
}

#ifdef _IRR_PS3_PLATFORM_
bool CEGLManager::getSurfaceSize(u32 &width, u32 &height) const
{
	EGLint surfaceWidth = 0;
	EGLint surfaceHeight = 0;
	if (EglSurface == EGL_NO_SURFACE ||
			!eglQuerySurface(EglDisplay, EglSurface, EGL_WIDTH, &surfaceWidth) ||
			!eglQuerySurface(EglDisplay, EglSurface, EGL_HEIGHT, &surfaceHeight) ||
			surfaceWidth <= 0 || surfaceHeight <= 0)
		return false;
	width = static_cast<u32>(surfaceWidth);
	height = static_cast<u32>(surfaceHeight);
	return true;
}
#endif

bool CEGLManager::generateContext()
{
	EGL_PS3_BOOT_MARK("E8 EGL context creation entered");
	if (EglDisplay == EGL_NO_DISPLAY || EglSurface == EGL_NO_SURFACE)
		return false;

	if (EglContext != EGL_NO_CONTEXT)
		return true;

	EGLint OpenGLESVersion = 0;

	switch (Params.DriverType) {
	case EDT_OGLES2:
	case EDT_WEBGL1:
		OpenGLESVersion = 2;
		break;
	default:
		break;
	}

	EGLint ContextAttrib[] = { EGL_NONE };
	const EGLint GLESContextAttrib[] = {
#ifdef EGL_VERSION_1_3
		EGL_CONTEXT_CLIENT_VERSION, OpenGLESVersion,
#endif
		EGL_NONE
	};

#ifdef EGL_VERSION_1_2
	// RSXGL exposes desktop OpenGL through EGL_OPENGL_API. GLES clients
	// must explicitly bind the ES API before creating their context.
	if (OpenGLESVersion > 0) {
		if (!eglBindAPI(EGL_OPENGL_ES_API))
			return false;
	} else if (!eglBindAPI(EGL_OPENGL_API)) {
		return false;
	}
#endif

	const EGLint *attribs = OpenGLESVersion > 0 ? GLESContextAttrib : ContextAttrib;
	EGL_PS3_BOOT_MARK("E9 before eglCreateContext");
	EglContext = eglCreateContext(EglDisplay, EglConfig, EGL_NO_CONTEXT, attribs);

	if (EglContext == EGL_NO_CONTEXT) {
		const EGLint error = eglGetError();
		os::Printer::log("Could not create EGL context. EGL error: ", core::stringc((int)error), ELL_ERROR);
		EGL_PS3_BOOT_MARK("E9 EGL context creation failed");
		return false;
	}
	EGL_PS3_BOOT_MARK("E10 EGL context created");

	if (testEGLError()) {
		os::Printer::log("Could not create EGL context.", ELL_ERROR);
		return false;
	}

	os::Printer::log("EGL context created with OpenGLESVersion: ", core::stringc((int)OpenGLESVersion), ELL_DEBUG);

	return true;
}

void CEGLManager::destroyContext()
{
	if (EglContext == EGL_NO_CONTEXT)
		return;

	// We must unbind current EGL context before destroy it.
	eglMakeCurrent(EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroyContext(EglDisplay, EglContext);

	EglContext = EGL_NO_CONTEXT;
}

bool CEGLManager::activateContext(const SExposedVideoData &videoData, bool restorePrimaryOnZero)
{
	EGL_PS3_BOOT_MARK("E11 before eglMakeCurrent");
	if (!eglMakeCurrent(EglDisplay, EglSurface, EglSurface, EglContext)) {
		const EGLint error = eglGetError();
		os::Printer::log("Could not make EGL context current. EGL error: ", core::stringc((int)error), ELL_ERROR);
		EGL_PS3_BOOT_MARK("E12 eglMakeCurrent failed");
		return false;
	}

	if (testEGLError()) {
		os::Printer::log("Could not make EGL context current.");
		EGL_PS3_BOOT_MARK("E12 eglMakeCurrent debug error");
		return false;
	}
	EGL_PS3_BOOT_MARK("E13 EGL context made current");
	return true;
}

const SExposedVideoData &CEGLManager::getContext() const
{
	return Data;
}

void *CEGLManager::getProcAddress(const std::string &procName)
{
	void *proc = (void *)eglGetProcAddress(procName.c_str());
#ifdef _IRR_PS3_PLATFORM_
	++ps3ProcLookupCount;
	if (proc == 0) {
		++ps3ProcNullCount;
		if (ps3ProcMissingStored < 8) {
			std::snprintf(ps3ProcMissingNames[ps3ProcMissingStored],
				sizeof(ps3ProcMissingNames[0]), "%.95s", procName.c_str());
			++ps3ProcMissingStored;
		}
	}
#endif
	return proc;
}

bool CEGLManager::swapBuffers()
{
#if defined(_IRR_PS3_PLATFORM_)
	static unsigned int ps3EglSwapCount = 0;
	if (ps3EglSwapCount < 2)
		EGL_PS3_BOOT_MARK(ps3EglSwapCount == 0 ?
				"PRESENT_TEST entering first eglSwapBuffers" :
				"PRESENT_TEST entering second eglSwapBuffers");
#endif
	const EGLBoolean result = eglSwapBuffers(EglDisplay, EglSurface);
#if defined(_IRR_PS3_PLATFORM_)
	if (ps3EglSwapCount < 2) {
		char message[128];
		std::snprintf(message, sizeof(message), "PRESENT_TEST eglSwapBuffers #%u returned %s",
				ps3EglSwapCount + 1, result == EGL_TRUE ? "EGL_TRUE" : "EGL_FALSE");
		EGL_PS3_BOOT_MARK(message);
		if (result != EGL_TRUE) {
			const EGLint error = eglGetError();
			std::snprintf(message, sizeof(message), "PRESENT_TEST eglGetError=0x%04x",
					static_cast<unsigned int>(error));
			EGL_PS3_BOOT_MARK(message);
		}
	}
	++ps3EglSwapCount;
#endif
	return result == EGL_TRUE;
}

bool CEGLManager::testEGLError()
{
	if (!Params.DriverDebug)
		return false;
	EGLint status = eglGetError();

	switch (status) {
	case EGL_SUCCESS:
		return false;
	case EGL_NOT_INITIALIZED:
		os::Printer::log("Not Initialized", ELL_ERROR);
		break;
	case EGL_BAD_ACCESS:
		os::Printer::log("Bad Access", ELL_ERROR);
		break;
	case EGL_BAD_ALLOC:
		os::Printer::log("Bad Alloc", ELL_ERROR);
		break;
	case EGL_BAD_ATTRIBUTE:
		os::Printer::log("Bad Attribute", ELL_ERROR);
		break;
	case EGL_BAD_CONTEXT:
		os::Printer::log("Bad Context", ELL_ERROR);
		break;
	case EGL_BAD_CONFIG:
		os::Printer::log("Bad Config", ELL_ERROR);
		break;
	case EGL_BAD_CURRENT_SURFACE:
		os::Printer::log("Bad Current Surface", ELL_ERROR);
		break;
	case EGL_BAD_DISPLAY:
		os::Printer::log("Bad Display", ELL_ERROR);
		break;
	case EGL_BAD_SURFACE:
		os::Printer::log("Bad Surface", ELL_ERROR);
		break;
	case EGL_BAD_MATCH:
		os::Printer::log("Bad Match", ELL_ERROR);
		break;
	case EGL_BAD_PARAMETER:
		os::Printer::log("Bad Parameter", ELL_ERROR);
		break;
	case EGL_BAD_NATIVE_PIXMAP:
		os::Printer::log("Bad Native Pixmap", ELL_ERROR);
		break;
	case EGL_BAD_NATIVE_WINDOW:
		os::Printer::log("Bad Native Window", ELL_ERROR);
		break;
	case EGL_CONTEXT_LOST:
		os::Printer::log("Context Lost", ELL_ERROR);
		break;
	default:
		break;
	};

	return true;
}

}

#endif
