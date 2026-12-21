// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2013 celeron55, Perttu Ahola <celeron55@gmail.com>

#include "scripting_mainmenu.h"
#include "cpp_api/s_internal.h"
#include "lua_api/l_base.h"
#include "lua_api/l_http.h"
#include "lua_api/l_mainmenu.h"
#include "lua_api/l_mainmenu_sound.h"
#include "lua_api/l_menu_common.h"
#include "lua_api/l_util.h"
#include "lua_api/l_settings.h"
#include "log.h"
#include "filesys.h"
#include "porting.h"

extern "C" {
#include "lualib.h"
}

#define MAINMENU_NUM_ASYNC_THREADS 2

#if defined(__PS3__)
extern void ps3_boot_mark(const char *message);
#define PS3_SCRIPT_MARK(message) ps3_boot_mark(message)
#else
#define PS3_SCRIPT_MARK(message) ((void)0)
#endif



MainMenuScripting::MainMenuScripting(GUIEngine* guiengine):
		ScriptApiBase(ScriptingType::MainMenu),
		ScriptApiAsync()
{
	PS3_SCRIPT_MARK("MMS-01 constructor body entered");
	setGuiEngine(guiengine);
	PS3_SCRIPT_MARK("MMS-02 GUI engine assigned");

	SCRIPTAPI_PRECHECKHEADER

	PS3_SCRIPT_MARK("MMS-03 before initializeSecurity");
	initializeSecurity();
	PS3_SCRIPT_MARK("MMS-04 after initializeSecurity");

	lua_getglobal(L, "core");
	int top = lua_gettop(L);

	lua_newtable(L);
	lua_setglobal(L, "gamedata");

	// Initialize our lua_api modules
	PS3_SCRIPT_MARK("MMS-05 before initializeModApi");
	initializeModApi(L, top);
	PS3_SCRIPT_MARK("MMS-06 after initializeModApi");
	lua_pop(L, 1);

	// Push builtin initialization type
	lua_pushstring(L, "mainmenu");
	lua_setglobal(L, "INIT");

	infostream << "SCRIPTAPI: Initialized main menu modules" << std::endl;

	// Initialize async environment
	PS3_SCRIPT_MARK("MMS-07 before asyncEngine.initialize");
	asyncEngine.initialize(MAINMENU_NUM_ASYNC_THREADS, "async", true);
	PS3_SCRIPT_MARK("MMS-08 after asyncEngine.initialize");
}

void MainMenuScripting::initializeModApi(lua_State *L, int top)
{
	PS3_SCRIPT_MARK("MMS-API-01 before registerLuaClasses");
	registerLuaClasses(L, top);
	PS3_SCRIPT_MARK("MMS-API-02 after registerLuaClasses");

	// Initialize mod API modules
	PS3_SCRIPT_MARK("MMS-API-03 before ModApiMenuCommon::Initialize");
	ModApiMenuCommon::Initialize(L, top);
	PS3_SCRIPT_MARK("MMS-API-04 after ModApiMenuCommon::Initialize");
	PS3_SCRIPT_MARK("MMS-API-04 before ModApiMainMenu::Initialize");
	ModApiMainMenu::Initialize(L, top);
	PS3_SCRIPT_MARK("MMS-API-05 after ModApiMainMenu::Initialize");
	PS3_SCRIPT_MARK("MMS-API-05 before ModApiUtil::Initialize");
	ModApiUtil::Initialize(L, top);
	PS3_SCRIPT_MARK("MMS-API-06 after ModApiUtil::Initialize");
	PS3_SCRIPT_MARK("MMS-API-06 before ModApiMainMenuSound::Initialize");
	ModApiMainMenuSound::Initialize(L, top);
	PS3_SCRIPT_MARK("MMS-API-07 after ModApiMainMenuSound::Initialize");
	PS3_SCRIPT_MARK("MMS-API-07 before ModApiHttp::Initialize");
	ModApiHttp::Initialize(L, top);
	PS3_SCRIPT_MARK("MMS-API-08 after ModApiHttp::Initialize");

	asyncEngine.registerStateInitializer(registerLuaClasses);
	asyncEngine.registerStateInitializer(ModApiMenuCommon::InitializeAsync);
	asyncEngine.registerStateInitializer(ModApiMainMenu::InitializeAsync);
	asyncEngine.registerStateInitializer(ModApiUtil::InitializeAsync);
	asyncEngine.registerStateInitializer(ModApiHttp::InitializeAsync);
}

void MainMenuScripting::registerLuaClasses(lua_State *L, int top)
{
	LuaSettings::Register(L);
	MainMenuSoundHandle::Register(L);
}

#define RET_IF_STARTS_WITH(expr, ret) do { \
	if (std::string p = (expr); !p.empty() && fs::PathStartsWith(path, p)) \
		return (ret); \
	} while (0)
#define REJECT_PATH(expr) RET_IF_STARTS_WITH(expr, false)
#define ALLOW_PATH(expr) RET_IF_STARTS_WITH(expr, true)

bool MainMenuScripting::mayModifyPath(const std::string &path)
{
	// Safeguard: user and share paths can be equal, so exclude these explicitly.
	REJECT_PATH(fs::AbsolutePath(porting::path_share + DIR_DELIM "bin")); // binary folder (on windows)
	REJECT_PATH(fs::AbsolutePath(porting::path_share + DIR_DELIM "builtin"));

	ALLOW_PATH(fs::AbsolutePathPartial(fs::TempPath()));
	ALLOW_PATH(fs::AbsolutePathPartial(porting::path_user));
	ALLOW_PATH(fs::AbsolutePathPartial(porting::path_cache));

	return false;
}

bool MainMenuScripting::checkPathInternal(const std::string &abs_path, bool write_required,
	bool *write_allowed)
{
	if (mayModifyPath(abs_path)) {
		if (write_allowed)
			*write_allowed = true;
		return true;
	}
	// TODO?: global read access sounds too broad
	return !write_required;
}

void MainMenuScripting::reportAsyncError(const std::string &msg)
{
	// TODO: display error in GUIEngine or exit?
	errorstream << msg << std::endl;
}
