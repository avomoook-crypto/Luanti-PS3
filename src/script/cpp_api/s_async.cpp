// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2013 sapier, <sapier AT gmx DOT net>

#include <cstdio>
#include <cstdlib>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include "s_async.h"
#include "log.h"
#include "settings.h"
#include "porting.h"
#include "filesys.h"
#include "util/hashing.h"
#include "util/hex.h"
#include "util/thread.h"
#include "common/c_internal.h"
#include "common/c_packer.h"
#include "lua_api/l_base.h"

#if defined(__PS3__)
extern void ps3_boot_mark(const char *message);
#define PS3_ASYNC_MARK(message) ps3_boot_mark(message)
#else
#define PS3_ASYNC_MARK(message) ((void)0)
#endif


// if a job is waiting for this duration, an additional thread will be spawned
static constexpr int AUTOSCALE_DELAY_MS = 1000;
// if jobs are waiting for this duration, a warning is printed
static constexpr int STUCK_DELAY_MS = 11500;

/******************************************************************************/
AsyncEngine::~AsyncEngine()
{
	// Request all threads to stop
	for (AsyncWorkerThread *workerThread : workerThreads) {
		workerThread->stop();
	}

	// Wake up all threads
	for (auto it : workerThreads) {
		(void)it;
		jobQueueCounter.post();
	}

	// Wait for threads to finish
	infostream << "AsyncEngine: Waiting for " << workerThreads.size()
		<< " threads" << std::endl;
	for (AsyncWorkerThread *workerThread : workerThreads) {
		workerThread->wait();
	}

	for (AsyncWorkerThread *workerThread : workerThreads) {
		delete workerThread;
	}

	jobQueueMutex.lock();
	jobQueue.clear();
	jobQueueMutex.unlock();
	workerThreads.clear();
}

/******************************************************************************/
void AsyncEngine::registerStateInitializer(StateInitializer func)
{
	FATAL_ERROR_IF(initDone, "Initializer may not be registered after init");
	stateInitializers.push_back(func);
}

/******************************************************************************/
void AsyncEngine::initialize(unsigned int num_engines, const char *init_type, bool enable_security)
{
	FATAL_ERROR_IF(initDone, "Already initialized");
	initDone = true;

	assert(parent && init_type);
	this->initType = init_type;
	this->enableSecurity = enable_security;

	if (num_engines == 0) {
		// Leave one core for the main thread and one for whatever else
		autoscaleMaxWorkers = Thread::getNumberOfProcessors();
		if (autoscaleMaxWorkers >= 2)
			autoscaleMaxWorkers -= 2;
		infostream << "AsyncEngine: using at most " << autoscaleMaxWorkers
			<< " threads with automatic scaling" << std::endl;

		addWorkerThread();
	} else {
		for (unsigned int i = 0; i < num_engines; i++)
			addWorkerThread();
	}
}

void AsyncEngine::addWorkerThread()
{
	AsyncWorkerThread *toAdd = new AsyncWorkerThread(this,
		std::string("AsyncWorker-") + std::to_string(workerThreads.size()));
	workerThreads.push_back(toAdd);
	PS3_ASYNC_MARK("ASY-START-01 before Thread::start");
	toAdd->start();
	PS3_ASYNC_MARK("ASY-START-02 after Thread::start");
}

/******************************************************************************/

u32 AsyncEngine::queueAsyncJob(LuaJobInfo &&job)
{
	MutexAutoLock autolock(jobQueueMutex);
	u32 jobId = jobIdCounter++;

	assert(!job.function.empty());
	job.id = jobId;
	jobQueue.push_back(std::move(job));

	jobQueueCounter.post();
	return jobId;
}

u32 AsyncEngine::queueAsyncJob(std::string &&func, PackedValue *params,
		const std::string &mod_origin)
{
	LuaJobInfo to_add(std::move(func), params, mod_origin);
	return queueAsyncJob(std::move(to_add));
}

bool AsyncEngine::cancelAsyncJob(u32 id)
{
	MutexAutoLock autolock(jobQueueMutex);
	for (auto job = jobQueue.begin(); job != jobQueue.end(); job++) {
		if (job->id == id) {
			jobQueue.erase(job);
			return true;
		}
	}
	return false;
}

/******************************************************************************/
bool AsyncEngine::getJob(LuaJobInfo *job)
{
	jobQueueCounter.wait();
	jobQueueMutex.lock();

	bool retval = false;

	if (!jobQueue.empty()) {
		*job = std::move(jobQueue.front());
		jobQueue.pop_front();
		retval = true;
	}
	jobQueueMutex.unlock();

	return retval;
}

/******************************************************************************/
void AsyncEngine::putJobResult(LuaJobInfo &&result)
{
	resultQueueMutex.lock();
	resultQueue.emplace_back(std::move(result));
	resultQueueMutex.unlock();
}

/******************************************************************************/
void AsyncEngine::step(lua_State *L)
{
	stepJobResults(L);
	stepAutoscale();
	stepStuckWarning();
}

void AsyncEngine::stepJobResults(lua_State *L)
{
	int error_handler = PUSH_ERROR_HANDLER(L);
	lua_getglobal(L, "core");

	ScriptApiBase *script = ModApiBase::getScriptApiBase(L);

	MutexAutoLock autolock(resultQueueMutex);
	while (!resultQueue.empty()) {
		LuaJobInfo j = std::move(resultQueue.front());
		resultQueue.pop_front();

		lua_getfield(L, -1, "async_event_handler");
		if (lua_isnil(L, -1))
			FATAL_ERROR("Async event handler does not exist!");
		luaL_checktype(L, -1, LUA_TFUNCTION);

		lua_pushinteger(L, j.id);
		script_unpack(L, j.result_ext.get());

		// Call handler
		const char *origin = j.mod_origin.empty() ? nullptr : j.mod_origin.c_str();
		script->setOriginDirect(origin);
		int result = lua_pcall(L, 2, 0, error_handler);
		if (result)
			script_error(L, result, origin, "<async>");
	}

	lua_pop(L, 2); // Pop core and error handler
}

void AsyncEngine::stepAutoscale()
{
	if (workerThreads.size() >= autoscaleMaxWorkers)
		return;

	MutexAutoLock autolock(jobQueueMutex);

	// 2) If the timer elapsed, check again
	if (autoscaleTimer && porting::getTimeMs() >= autoscaleTimer) {
		autoscaleTimer = 0;
		// Determine overlap with previous snapshot
		size_t n = compareJobs(autoscaleSeenJobs);
		infostream << "AsyncEngine: " << n << " jobs were still waiting after "
			<< AUTOSCALE_DELAY_MS << "ms, adding more threads." << std::endl;
		// Start this many new threads
		while (workerThreads.size() < autoscaleMaxWorkers && n > 0) {
			addWorkerThread();
			n--;
		}
		return;
	}

	// 1) Check queue contents
	if (!autoscaleTimer && !jobQueue.empty()) {
		autoscaleSeenJobs.clear();
		snapshotJobs(autoscaleSeenJobs);
		autoscaleTimer = porting::getTimeMs() + AUTOSCALE_DELAY_MS;
	}
}

void AsyncEngine::stepStuckWarning()
{
	MutexAutoLock autolock(jobQueueMutex);

	// 2) If the timer elapsed, check again
	if (stuckTimer && porting::getTimeMs() >= stuckTimer) {
		stuckTimer = 0;
		size_t n = compareJobs(stuckSeenJobs);
		if (n > 0) {
			warningstream << "AsyncEngine: " << n << " jobs seem to be stuck in queue"
				" (" << workerThreads.size() << " workers active)" << std::endl;
		}
		// fallthrough
	}

	// 1) Check queue contents
	if (!stuckTimer && !jobQueue.empty()) {
		stuckSeenJobs.clear();
		snapshotJobs(stuckSeenJobs);
		stuckTimer = porting::getTimeMs() + STUCK_DELAY_MS;
	}
}

/******************************************************************************/
bool AsyncEngine::prepareEnvironment(lua_State* L, int top)
{
	// Run isolated platform smoke tests before loading builtin/init.lua. These
	// keep the loader investigation from depending on the contents of that file.
	PS3_ASYNC_MARK("SELFTEST-SHA256-01 before SHA256 abc");
	const std::string sha256_abc = hex_encode(hashing::sha256("abc"));
	if (sha256_abc == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
		PS3_ASYNC_MARK("SELFTEST-SHA256-02 PASS");
	} else {
		errorstream << "PS3 SHA256 self-test FAILED: " << sha256_abc << std::endl;
		PS3_ASYNC_MARK("SELFTEST-SHA256-02 FAIL");
	}

	PS3_ASYNC_MARK("SELFTEST-LUA-01 before luaL_loadbuffer");
	static constexpr char lua_smoke[] = "return 1";
	const int lua_smoke_result = luaL_loadbuffer(L, lua_smoke,
			sizeof(lua_smoke) - 1, "=ps3-lua-loadbuffer-smoke");
	if (lua_smoke_result == 0) {
		lua_pop(L, 1); // Discard the compiled smoke-test chunk.
		PS3_ASYNC_MARK("SELFTEST-LUA-02 PASS");
	} else {
		const char *lua_smoke_error = lua_tostring(L, -1);
		errorstream << "PS3 Lua loadbuffer self-test FAILED ("
				<< lua_smoke_result << "): "
				<< (lua_smoke_error ? lua_smoke_error : "(no Lua error string)")
				<< std::endl;
		lua_pop(L, 1);
		PS3_ASYNC_MARK("SELFTEST-LUA-02 FAIL");
	}

	PS3_ASYNC_MARK("ASY-ENV-01 before state initializers");
	for (const auto &init : stateInitializers) {
		PS3_ASYNC_MARK("ASY-ENV-02 before state initializer");
		init(L, top);
		PS3_ASYNC_MARK("ASY-ENV-03 state initializer completed");
	}
	PS3_ASYNC_MARK("ASY-ENV-04 before builtin init.lua");
	PS3_ASYNC_MARK("ASY-ENV-04A before setting INIT global");
	lua_pushstring(L, initType);
	lua_setglobal(L, "INIT");
	PS3_ASYNC_MARK("ASY-ENV-04B after setting INIT global");

	PS3_ASYNC_MARK("ASY-ENV-04C before getScriptApiBase");
	auto *script = ModApiBase::getScriptApiBase(L);
	PS3_ASYNC_MARK("ASY-ENV-04D after getScriptApiBase");
	try {
		PS3_ASYNC_MARK("ASY-ENV-04E before builtin path construction");
		const std::string builtin_init_path = ScriptApiBase::getBuiltinLuaPath() + DIR_DELIM + "init.lua";
		PS3_ASYNC_MARK("ASY-ENV-04F after builtin path construction");
		script->loadMod(builtin_init_path, BUILTIN_MOD_NAME);
		script->checkSetByBuiltin();
		PS3_ASYNC_MARK("ASY-ENV-05 builtin init.lua completed");
	} catch (const ModError &e) {
		errorstream << "Execution of async base environment failed: "
			<< e.what() << std::endl;
		parent->reportAsyncError(e.what());
		return false;
	}

	PS3_ASYNC_MARK("ASY-ENV-06 before onAsyncEnvSetup");
	bool setup_ok = parent->onAsyncEnvSetup(script);
	PS3_ASYNC_MARK("ASY-ENV-07 after onAsyncEnvSetup");
	return setup_ok;
}

AsyncWorkerThread::AsyncWorkerThread(AsyncEngine* jobDispatcher,
		const std::string &name) :
	ScriptApiBase(ScriptingType::Async),
	Thread(name),
	jobDispatcher(jobDispatcher)
{
	lua_State *L = getStack();

	PS3_ASYNC_MARK("ASY-WORKER-01 constructor body entered");
	// Inherit gamedef from parent
	if (jobDispatcher->parent->getGameDef())
		setGameDef(jobDispatcher->parent->getGameDef());

	if (jobDispatcher->enableSecurity) {
		PS3_ASYNC_MARK("ASY-WORKER-02 before initializeSecurity");
		initializeSecurity();
		PS3_ASYNC_MARK("ASY-WORKER-03 after initializeSecurity");
	}
	else
		infostream << "AsyncWorkerThread: mod security is disabled!" << std::endl;

	// Prepare job lua environment
	lua_getglobal(L, "core");
	int top = lua_gettop(L);

	PS3_ASYNC_MARK("ASY-WORKER-04 before prepareEnvironment");
	if (!jobDispatcher->prepareEnvironment(L, top)) {
		// can't throw from here so we're stuck with this
		isErrored = true;
	}
	PS3_ASYNC_MARK("ASY-WORKER-05 after prepareEnvironment");
	lua_pop(L, 1);
}

AsyncWorkerThread::~AsyncWorkerThread()
{
	sanity_check(!isRunning());
}

bool AsyncWorkerThread::checkPathInternal(const std::string &abs_path,
	bool write_required, bool *write_allowed)
{
	return jobDispatcher->parent->checkPathInternal(abs_path, write_required, write_allowed);
}

void* AsyncWorkerThread::run()
{
	if (isErrored)
		return nullptr;

	lua_State *L = getStack();

	int error_handler = PUSH_ERROR_HANDLER(L);

	auto report_error = [this] (const ModError &e) {
		jobDispatcher->parent->reportAsyncError(e.what());
	};

	lua_getglobal(L, "core");
	if (lua_isnil(L, -1)) {
		FATAL_ERROR("Unable to find core within async environment!");
	}

	// Main loop
	LuaJobInfo j;
	while (!stopRequested()) {
		// Wait for job
		if (!jobDispatcher->getJob(&j) || stopRequested())
			continue;

		lua_getfield(L, -1, "job_processor");
		if (lua_isnil(L, -1))
			FATAL_ERROR("Unable to get async job processor!");
		luaL_checktype(L, -1, LUA_TFUNCTION);

		if (luaL_loadbuffer(L, j.function.data(), j.function.size(), "=(async)")) {
			errorstream << "ASYNC WORKER: Unable to deserialize function" << std::endl;
			lua_pushnil(L);
		}
		script_unpack(L, j.params_ext.get());

		// Call it
		setOriginDirect(j.mod_origin.empty() ? nullptr : j.mod_origin.c_str());
		int result = lua_pcall(L, 2, 1, error_handler);
		if (result) {
			try {
				scriptError(result, "<async>");
			} catch (const ModError &e) {
				report_error(e);
			}
		} else {
			// Fetch result
			try {
				j.result_ext.reset(script_pack(L, -1));
			} catch (const ModError &e) {
				report_error(e);
				result = LUA_ERRERR;
			}
		}

		lua_pop(L, 1);  // Pop retval

		// Put job result
		if (result == 0)
			jobDispatcher->putJobResult(std::move(j));
	}

	lua_pop(L, 2);  // Pop core and error handler

	return 0;
}

u32 ScriptApiAsync::queueAsync(std::string &&serialized_func,
		PackedValue *param, const std::string &mod_origin)
{
	return asyncEngine.queueAsyncJob(std::move(serialized_func),
			param, mod_origin);
}

bool ScriptApiAsync::cancelAsync(u32 id)
{
	return asyncEngine.cancelAsyncJob(id);
}

void ScriptApiAsync::stepAsync()
{
	asyncEngine.step(getStack());
}
