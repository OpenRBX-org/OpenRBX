#include "script/ScriptContext.h"

#include "lua/lua.hpp"
#include "reflection/signal.h"
#include "script/LuaArguments.h"
#include "script/LuaAtomicClasses.h"
#include "script/LuaInstanceBridge.h"
#include "script/LuaLibraries.h"
#include "script/LuaMemory.h"
#include "script/LuaSignalBridge.h"
#include "script/Script.h"
#include "script/ScriptEvent.h"
#include "security/SecurityContext.h"
#include "util/ContentProvider.h"
#include "util/Name.h"
#include "util/scopedassign.h"
#include "util/standardout.h"
#include "v8datamodel/DebugSettings.h"
#include "v8datamodel/Stats.h"
#include "v8datamodel/Workspace.h"

#include <G3D/System.h>
#include <algorithm>
#include <cstdio>
#include <lualib.h>

static int contextCount;

static void openLibrary(lua_State* L, lua_CFunction function, const char* name)
{
	lua_pushcfunction(L, function, name);
	lua_pushstring(L, name);
	lua_call(L, 1, 0);
}

namespace RBX {

char sScriptContext[] = "ScriptContext";

Reflection::BoundProp<bool, 1> ScriptContext::propScriptsDisabled(
	"ScriptsDisabled",
	"State",
	&ScriptContext::scriptsDisabled,
	&ScriptContext::onChangedScriptEnabled,
	Reflection::PropertyDescriptor::UI
);

namespace Lua {

template <>
const char* Bridge<std::shared_ptr<Reflection::DescribedBase>, 0>::className = "Object";

void deferDestruction(lua_State* L, std::shared_ptr<void> object)
{
	ScriptContext::getContext(L).garbage.push_back(std::move(object));
}

} // namespace Lua

void ScriptContext::sandboxThread(lua_State* thread, Security::Identities identity)
{
	lua_newtable(thread);
	lua_newtable(thread);
	lua_pushliteral(thread, "__index");
	if (Security::Context::isInRole(identity, Security::Administrator)) {
		lua_getref(thread, trustedGlobals);
	}
	else {
		lua_pushvalue(thread, LUA_GLOBALSINDEX);
	}
	lua_settable(thread, -3);
	lua_setmetatable(thread, -2);
	lua_replace(thread, LUA_GLOBALSINDEX);

	setThreadIdentity(thread, identity);
}

void ScriptContext::gc()
{
	if (globalState) {
		lua_gc(globalState, LUA_GCCOLLECT, 0);
		releaseGarbage();
	}
}

void ScriptContext::releaseGarbage()
{
	while (!garbage.empty()) {
		std::vector<std::shared_ptr<void>> objects;
		objects.swap(garbage);
	}
}

ScriptContext& ScriptContext::getContext(lua_State* thread)
{
	return *static_cast<ScriptContext*>(lua_callbacks(thread)->userdata);
}

void ScriptContext::onUserThread(lua_State* parent, lua_State* thread)
{
	ScriptContext& context = getContext(thread);

	if (parent) {
		Lua::ThreadData* parentData = Lua::ThreadData::get(parent);
		lua_setthreaddata(thread, new Lua::ThreadData{parentData->identity, false, parentData->node});
		context.threadCount++;
	}
	else if (Lua::ThreadData* data = Lua::ThreadData::get(thread)) {
		context.garbage.push_back(std::move(data->node));
		delete data;
		context.threadCount--;
	}
}

void ScriptContext::onPreResume(lua_State* thread)
{
	Lua::ThreadData::get(thread)->yieldCaptured = false;
}

int ScriptContext::indexString(lua_State* L)
{
	bool trusted = Security::Context::isInRole(getThreadIdentity(L), Security::Administrator);

	lua_pushvalue(L, lua_upvalueindex(trusted ? 2 : 1));
	lua_pushvalue(L, 2);
	lua_gettable(L, -2);

	return 1;
}

int ScriptContext::tick(lua_State* L)
{
	lua_pushnumber(L, G3D::System::getTick());
	return 1;
}

void ScriptContext::onEvent(const RunService* source, RunTransition event)
{
	if (globalState) {
		lua_gc(globalState, LUA_GCCOLLECT, 0);
		releaseGarbage();
	}
}

} // namespace RBX

static std::string getFullName(RBX::Instance* instance)
{
	if (instance->getParent() != nullptr) {
		if (instance->getParent()->getParent() != nullptr) {
			return getFullName(instance->getParent()) + "." + instance->getName();
		}

		return instance->getName();
	}

	return "";
}

namespace RBX {

void Lua::CoordinateFrameBridge::pushCoordinateFrame(lua_State* L, G3D::CoordinateFrame CF)
{
	pushNewObject(L, CF);
}

void Lua::Vector3Bridge::pushVector3(lua_State* L, G3D::Vector3 color)
{
	pushNewObject(L, color);
}

void Lua::Color3Bridge::pushColor3(lua_State* L, G3D::Color3 color)
{
	pushNewObject(L, color);
}

unsigned int ScriptContext::getThreadCount() const
{
	return globalState ? threadCount : 0;
}

int ScriptContext::delay(lua_State* thread)
{
	if (lua_gettop(thread) != 2) {
		throw std::runtime_error("delay function requires 2 arguments");
	}

	double timout = lua_tonumber(thread, 1);

	Lua::ThreadRef functor(lua_newthread(thread));

	lua_pushvalue(thread, 2);

	lua_xmove(thread, functor.thread(), 1);

	getContext(thread).yieldEvent->queueWaiter(functor.thread(), timout);

	lua_pop(thread, 1);

	return 0;
}

int ScriptContext::wait(lua_State* thread)
{
	double timout = lua_tonumber(thread, 1);

	getContext(thread).yieldEvent->queueWaiter(thread, timout);

	return lua_yield(thread, 0);
}

int ScriptContext::print(lua_State* L)
{
	std::string message;

	int n = lua_gettop(L);
	int i;
	lua_getglobal(L, "tostring");
	for (i = 1; i <= n; i++) {
		if (i > 1) {
			message += ' ';
		}
		lua_pushvalue(L, -1);
		lua_pushvalue(L, i);
		lua_call(L, 1, 1);
		const char* s = lua_tostring(L, -1);
		if (s == nullptr) {
			throw std::runtime_error("'tostring' must return a string to 'print'");
		}
		message += s;
		if (i > 1) {
			fputs("\t", stdout);
		}
		lua_pop(L, 1);
	}

	StandardOut::singleton()->print(MESSAGE_OUTPUT, "%s", message.c_str());

	return 0;
}

} // namespace RBX

static unsigned int pushArguments(const std::vector<RBX::Reflection::Value>& arguments, lua_State* thread)
{
	unsigned int count = 0;

	std::vector<RBX::Reflection::Value>::const_iterator iter = arguments.begin();
	std::vector<RBX::Reflection::Value>::const_iterator end = arguments.end();
	while (iter != end) {
		count += RBX::Lua::LuaArguments::push(*iter, thread);
		++iter;
	}

	return count;
}

namespace RBX {

void ScriptContext::reportError(lua_State* thread)
{
	lua_Debug ar;

	StandardOut::singleton()->print(MESSAGE_ERROR, "%s", lua_tostring(thread, -1));

	if (DebugSettings::singleton().getStackTracingEnabled() && lua_getinfo(thread, 1, "sln", &ar)) {
		int level = 1;

		do {
			StandardOut::singleton()->print(
				MESSAGE_INFO, "   stack %s, line %d: %s", ar.source, ar.currentline, ar.name ? ar.name : ""
			);
		} while (lua_getinfo(thread, ++level, "sln", &ar));

		StandardOut::singleton()->print(MESSAGE_INFO, "   stack end");
	}
}

void ScriptContext::disassociateState(Script* script)
{
	if (script->association().contains<std::shared_ptr<Lua::ThreadRef::Node>>()) {
		script->association().get<std::shared_ptr<Lua::ThreadRef::Node>>()->eraseAllRefs();
		script->association().remove<std::shared_ptr<Lua::ThreadRef::Node>>();
	}
}

void ScriptContext::removeScript(Script* script)
{
	if (scripts.erase(script)) {
		disassociateState(script);

		std::vector<std::shared_ptr<Script>>::iterator iter =
			std::find(pendingScripts.begin(), pendingScripts.end(), shared_from(script));
		if (iter != pendingScripts.end()) {
			pendingScripts.erase(iter);
		}
	}
}

} // namespace RBX

static void readResults(
	std::unique_ptr<std::vector<RBX::Reflection::Value>>& result, lua_State* thread, unsigned int returnCount
)
{
	result.reset(new std::vector<RBX::Reflection::Value>(returnCount));

	for (unsigned int i = 0; i < returnCount; i++) {
		RBX::Reflection::Value& value = result->at(i);
		RBX::Lua::LuaArguments::get(thread, i + 1, value);
	}
}

namespace RBX {

void ScriptContext::closeState()
{
	if (!globalState) {
		return;
	}

	commandLineSandbox.reset();

	try {
		Lua::ThreadRef::Node::get(globalState)->eraseAllRefs();

		std::set<Script*> copy(scripts);
		std::for_each(copy.begin(), copy.end(), [this](Script* script) { disassociateState(script); });

		for (const std::weak_ptr<Lua::ThreadRef::Node>& weak : scriptNodes) {
			if (std::shared_ptr<Lua::ThreadRef::Node> node = weak.lock()) {
				node->eraseAllRefs();
			}
		}
		scriptNodes.clear();

		yieldEvent.reset();
	}
	catch (std::exception& e) {
		StandardOut::singleton()->print(MESSAGE_ERROR, "Exception thrown while cleaning up Lua: %s", e.what());
	}

	Lua::ThreadData* mainThreadData = Lua::ThreadData::get(globalState);
	lua_close(globalState);
	globalState = nullptr;
	delete mainThreadData;
	releaseGarbage();
	contextCount--;

	{
		unsigned int heapSize;
		unsigned int heapCount;
		unsigned int maxHeapSize;
		unsigned int maxHeapCount;
		allocator->getHeapStats(heapSize, heapCount, maxHeapSize, maxHeapCount);
		StandardOut::singleton()->print(
			MESSAGE_INFO, "Script Heap Stats: Max Size = %d bytes, Max Count = %d blocks", maxHeapSize, maxHeapCount
		);
		allocator->clearHeapMax();

		if (contextCount == 0 && (heapSize > 0 || heapCount > 0)) {
			StandardOut::singleton()->print(
				MESSAGE_ERROR, "Script memory leaks: %d bytes, %d blocks", heapSize, heapCount
			);
		}
	}
}

ScriptContext::ScriptContext()
	: globalState(nullptr), threadCount(0), trustedGlobals(LUA_NOREF), runningThread(nullptr),
	  nextPendingScripts(std::chrono::floor<std::chrono::seconds>(std::chrono::steady_clock::now())),
	  scriptsDisabled(false)
{
	setName("Script Context");
}

ScriptContext::~ScriptContext() = default;

ScriptContext::ScriptImpersonator::ScriptImpersonator(lua_State* thread) : Impersonator(getThreadIdentity(thread))
{
}

int ScriptContext::settings(lua_State* thread)
{
	Security::Context::current().requirePermission(Security::Administrator, nullptr);

	Lua::SharedPtrBridge<Reflection::DescribedBase>::push(thread, GlobalSettings::singleton());

	return 1;
}

int ScriptContext::trustedThread(lua_State* thread)
{
	bool trusted = Security::Context::current().hasPermission(Security::Administrator);
	lua_pushboolean(thread, trusted ? 1 : 0);

	return 1;
}

static int loadAux(lua_State* L, int status)
{
	if (status == 0) {
		return 1;
	}
	else {
		lua_pushnil(L);
		lua_insert(L, -2);
		return 2;
	}
}

int ScriptContext::loadfile(lua_State* L)
{
	Security::Context::current().requirePermission(Security::Administrator, "loadfile");

	ContentId contentId(luaL_checkstring(L, 1));
	std::string file = ContentProvider::singleton().getFile(contentId);

	return loadAux(L, Lua::loadFile(L, file));
}

int ScriptContext::stats(lua_State* L)
{
	Security::Context::current().requirePermission(Security::Administrator, "Stats");

	Lua::SharedPtrBridge<Reflection::DescribedBase>::push(
		L, shared_from(ServiceProvider::create<Stats::StatsService>(&getContext(L)))
	);

	return 1;
}

int ScriptContext::dofile(lua_State* L)
{
	Security::Context::current().requirePermission(Security::Administrator, "dofile");

	const char* fname = luaL_checkstring(L, 1);
	int n = lua_gettop(L);

	ContentId contentId(fname);
	std::string file = ContentProvider::singleton().getFile(contentId);

	if (Lua::loadFile(L, file) != 0) {
		lua_error(L);
	}

	lua_call(L, 0, LUA_MULTRET);

	return lua_gettop(L) - n;
}

void ScriptContext::onServiceProvider(const ServiceProvider* oldProvider, const ServiceProvider* newProvider)
{
	stopListening<RunService, RunTransition>(runService, this);
	stopListening<RunService, Heartbeat>(runService, this);

	if (oldProvider && !newProvider) {
		closeState();
	}

	if (statsItem) {
		statsItem->setParent(nullptr);
		statsItem.reset();
	}

	Instance::onServiceProvider(oldProvider, newProvider);

	Stats::StatsService* stats = newProvider ? newProvider->create<Stats::StatsService>() : nullptr;
	if (stats) {
		statsItem = Creatable<Instance>::create<Stats::Item>("Lua");
		statsItem->setParent(stats);
		statsItem->createBoundChildItem("disabled", scriptsDisabled);
		statsItem->createChildItem<int>("threads", [this] { return getThreadCount(); });
	}

	runService = shared_from(newProvider ? newProvider->create<RunService>() : nullptr);

	startListening<RunService, RunTransition>(runService, this);
	startListening<RunService, Heartbeat>(runService, this);
}

ScriptContext::Result ScriptContext::resume(lua_State* thread, int narg)
{
	int result;

	{
		lua_State* from = runningThread;
		ScopedAssign<lua_State*> running(runningThread, thread);
		ScriptImpersonator impersonate(thread);
		result = lua_resume(thread, from, narg);
	}

	releaseGarbage();

	switch (result) {
	case 0:
		return Success;

	case LUA_YIELD:
		if (!Lua::ThreadData::get(thread)->yieldCaptured) {
			yieldEvent->queueWaiter(thread);
		}
		return Yield;

	default:
		reportError(thread);
		return Error;
	}
}

void ScriptContext::openLibraries(lua_State* thread)
{
	lua_pop(thread, luaopen_base(thread));
	openLibrary(thread, luaopen_coroutine, "coroutine");
	openLibrary(thread, luaopen_string, "string");
	openLibrary(thread, luaopen_math, "math");
	openLibrary(thread, luaopen_table, "table");
	Lua::openBaseExtras(thread);

	Lua::CoordinateFrameBridge::registerClassLibrary(thread);
	Lua::Vector3Bridge::registerClassLibrary(thread);
	Lua::Color3Bridge::registerClassLibrary(thread);
	Lua::BrickColorBridge::registerClassLibrary(thread);
	Lua::ObjectBridge::registerInstanceClassLibrary(thread);

	lua_pushstring(thread, "game");
	Lua::SharedPtrBridge<Reflection::DescribedBase>::push(thread, getRootAncestor()->shared_from_this());
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "workspace");
	Lua::SharedPtrBridge<Reflection::DescribedBase>::push(
		thread, ServiceProvider::find<Workspace>(this)->shared_from_this()
	);
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "print");
	lua_pushcfunction(thread, print, "print");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "tick");
	lua_pushcfunction(thread, tick, "tick");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "wait");
	lua_pushcfunction(thread, wait, "wait");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "delay");
	lua_pushcfunction(thread, delay, "delay");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "trustedThread");
	lua_pushcfunction(thread, trustedThread, "trustedThread");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "dofile");
	lua_pushcfunction(thread, dofile, "dofile");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "loadfile");
	lua_pushcfunction(thread, loadfile, "loadfile");
	lua_settable(thread, LUA_GLOBALSINDEX);

	lua_pushstring(thread, "stats");
	lua_pushcfunction(thread, stats, "stats");
	lua_settable(thread, LUA_GLOBALSINDEX);
}

void ScriptContext::openTrustedGlobals()
{
	lua_State* builder = lua_newthread(globalState);
	Lua::ScopedPopper popper(globalState, 1);

	lua_newtable(builder);
	lua_replace(builder, LUA_GLOBALSINDEX);

	lua_getfield(globalState, LUA_REGISTRYINDEX, "_LOADED");
	lua_newtable(globalState);
	lua_setfield(globalState, LUA_REGISTRYINDEX, "_LOADED");

	openLibraries(builder);

	lua_setfield(globalState, LUA_REGISTRYINDEX, "_LOADED");

	lua_pushnil(builder);
	while (lua_next(builder, LUA_GLOBALSINDEX)) {
		if (lua_istable(builder, -1) && !lua_rawequal(builder, -1, LUA_GLOBALSINDEX)) {
			lua_setreadonly(builder, -1, true);
		}
		lua_pop(builder, 1);
	}

	lua_pushliteral(globalState, "");
	lua_getmetatable(globalState, -1);
	lua_getfield(globalState, LUA_GLOBALSINDEX, "string");
	lua_getfield(builder, LUA_GLOBALSINDEX, "string");
	lua_xmove(builder, globalState, 1);
	lua_pushcclosure(globalState, indexString, "__index", 2);
	lua_setfield(globalState, -2, "__index");
	lua_setreadonly(globalState, -1, true);
	lua_pop(globalState, 2);

	lua_pushvalue(globalState, LUA_GLOBALSINDEX);
	lua_xmove(globalState, builder, 1);
	lua_setfield(builder, LUA_GLOBALSINDEX, "_G");

	lua_getfield(globalState, LUA_GLOBALSINDEX, "shared");
	lua_xmove(globalState, builder, 1);
	lua_setfield(builder, LUA_GLOBALSINDEX, "shared");

	lua_pushvalue(builder, LUA_GLOBALSINDEX);
	lua_setreadonly(builder, -1, true);
	trustedGlobals = lua_ref(builder, -1);
	lua_pop(builder, 1);
}

void ScriptContext::openState()
{
	if (!globalState) {
		allocator.reset(new LuaAllocator());
		globalState = lua_newstate(LuaAllocator::alloc, allocator.get());
		if (!globalState) {
			throw std::runtime_error("Failed to create Lua state");
		}

		contextCount++;

		lua_Callbacks* callbacks = lua_callbacks(globalState);
		callbacks->userdata = this;
		callbacks->userthread = onUserThread;
		callbacks->preresume = onPreResume;

		lua_setthreaddata(globalState, new Lua::ThreadData());
		threadCount = 1;

		Lua::SharedPtrBridge<Reflection::DescribedBase>::registerClass(globalState);
		Lua::SharedPtrBridge<Reflection::SignalInstance>::registerClass(globalState);
		Lua::Bridge<Signals::Connection, 1>::registerClass(globalState);
		Lua::Bridge<G3D::CoordinateFrame, 1>::registerClass(globalState);
		Lua::Bridge<G3D::Vector3, 1>::registerClass(globalState);
		Lua::Bridge<G3D::Color3, 1>::registerClass(globalState);
		Lua::Bridge<BrickColor, 1>::registerClass(globalState);

		Lua::SharedPtrBridge<Reflection::DescribedBase>::registerClassLibrary(globalState);
		Lua::SharedPtrBridge<Reflection::SignalInstance>::registerClassLibrary(globalState);

		Lua::ThreadRef::Node::create(globalState);

		openLibraries(globalState);

		lua_pushstring(globalState, "shared");
		lua_newtable(globalState);
		lua_settable(globalState, LUA_GLOBALSINDEX);

		openTrustedGlobals();

		yieldEvent.reset(new Lua::YieldingThreads(this));
	}
}

void ScriptContext::setThreadIdentity(lua_State* thread, Security::Identities identity)
{
	Lua::ThreadData::get(thread)->identity = identity;

	if (Security::Context::isInRole(identity, Security::Administrator) && DebugSettings::singleton().getioEnabled()) {
		lua_rawgetfield(thread, LUA_REGISTRYINDEX, "io");
		if (lua_isnil(thread, -1)) {
			lua_pop(thread, 1);
			lua_pushcfunction(thread, Lua::openIoLibrary, "io");
			lua_call(thread, 0, 1);
			lua_pushvalue(thread, -1);
			lua_rawsetfield(thread, LUA_REGISTRYINDEX, "io");
		}
		lua_setfield(thread, LUA_GLOBALSINDEX, "io");
	}

	lua_pushstring(thread, "settings");
	lua_pushcfunction(thread, settings, "settings");
	lua_settable(thread, LUA_GLOBALSINDEX);
}

void ScriptContext::resume(
	lua_State* thread,
	std::function<unsigned int(lua_State*)> pushArguments,
	std::function<void(lua_State*, unsigned int)> readResults
)
{
	int top = lua_gettop(thread);

	int narg = pushArguments(thread);

	if (resume(thread, narg) != Error) {
		const int returnCount = lua_gettop(thread) - top + 1;

		try {
			readResults(thread, returnCount);
		}
		catch (...) {
			lua_pop(thread, returnCount);
			throw;
		}

		lua_pop(thread, returnCount);
	}
	else {
		std::string err = lua_tostring(thread, -1);
		lua_settop(thread, 0);
		throw std::runtime_error(err);
	}
}

void ScriptContext::startScript(std::shared_ptr<Script> script)
{
	if (scriptsDisabled) {
		pendingScripts.push_back(script);
		return;
	}

	std::shared_ptr<const std::string> code = script->requestCode();
	if (!code) {
		pendingScripts.push_back(script);
		return;
	}

	openState();

	lua_State* thread = lua_newthread(globalState);
	if (!thread) {
		StandardOut::singleton()->print(
			MESSAGE_ERROR, "Unable to create a new thread for %s. It did not execute", script->getName().c_str()
		);
		return;
	}

	Lua::ScopedPopper popper(globalState, 1);

	sandboxThread(thread, Security::GameScript);

	std::shared_ptr<Lua::ThreadRef::Node> node = Lua::ThreadRef::Node::create(thread);
	script->association().get<std::shared_ptr<Lua::ThreadRef::Node>>() = node;
	std::erase_if(scriptNodes, [](const std::weak_ptr<Lua::ThreadRef::Node>& entry) { return entry.expired(); });
	scriptNodes.push_back(node);

	Lua::SharedPtrBridge<Reflection::DescribedBase>::push(thread, script);
	lua_setfield(thread, LUA_GLOBALSINDEX, "script");

	std::string name = std::string("=") + getFullName(script.get());
	if (Lua::loadBuffer(thread, code->c_str(), code->size(), name.c_str())) {
		StandardOut::singleton()->print(MESSAGE_ERROR, "%s", lua_tostring(thread, -1));
		lua_pop(thread, 1);
	}
	else {
		resume(thread, 0);
	}

	lua_settop(thread, 0);
}

void ScriptContext::executeInNewThread(
	Security::Identities identity,
	const char* script,
	const char* name,
	std::function<unsigned int(lua_State*)> pushArguments,
	std::function<void(lua_State*, unsigned int)> readResults
)
{
	openState();

	lua_State* parent;
	lua_State* thread;

	if (identity == Security::CmdLine) {
		if (!commandLineSandbox.thread()) {
			commandLineSandbox = lua_newthread(globalState);
			if (!commandLineSandbox.thread()) {
				throw std::runtime_error("Unable to create trusted sandbox thread");
			}
			sandboxThread(commandLineSandbox.thread(), Security::CmdLine);
			lua_pop(globalState, 1);
		}

		parent = commandLineSandbox.thread();
		thread = lua_newthread(parent);
	}
	else {
		parent = globalState;
		thread = lua_newthread(parent);
		sandboxThread(thread, identity);
	}

	if (!thread) {
		StandardOut::singleton()->print(MESSAGE_ERROR, "ScriptContext::execute: Unable to create a new thread");
		throw std::runtime_error("Unable to create a new thread");
	}

	Lua::ScopedPopper popper(parent, 1);

	std::string sName = "=";
	if (name) {
		sName += name;
	}
	else {
		sName += "Script";
	}

	if (Lua::loadBuffer(thread, script, strlen(script), sName.c_str())) {
		std::string err = lua_tostring(thread, -1);
		lua_pop(thread, 1);

		StandardOut::singleton()->print(MESSAGE_ERROR, "%s", err.c_str());
		throw std::runtime_error(err);
	}

	resume(thread, pushArguments, readResults);
}

void ScriptContext::call(
	const Lua::FunctionRef& function,
	std::function<unsigned int(lua_State*)> pushArguments,
	std::function<void(lua_State*, unsigned int)> readResults
)
{
	if (!function.thread()) {
		throw std::runtime_error("Cannot call a nil function");
	}

	lua_pushfunction(function.thread(), function);
	resume(function.thread(), pushArguments, readResults);
}

void ScriptContext::startPendingScripts()
{
	if (!scriptsDisabled) {
		std::vector<std::shared_ptr<Script>> copy(pendingScripts);
		pendingScripts.clear();

		std::for_each(copy.begin(), copy.end(), [this](const std::shared_ptr<Script>& script) { startScript(script); });
	}
}

void ScriptContext::onChangedScriptEnabled(const Reflection::PropertyDescriptor&)
{
	if (scriptsDisabled) {
		startPendingScripts();
	}
}

void ScriptContext::addScript(Script* script)
{
	if (scripts.insert(script).second == true) {
		if (!script->isDisabled()) {
			startScript(shared_from(script));
		}
	}
}

static unsigned int pushNoArguments(lua_State* thread)
{
	return 0;
}

static void ignoreResults(lua_State* thread, unsigned int count)
{
}

void ScriptContext::executeInNewThread(Security::Identities identity, const char* script, const char* name)
{
	executeInNewThread(identity, script, name, pushNoArguments, ignoreResults);
}

std::unique_ptr<std::vector<Reflection::Value>> ScriptContext::call(
	const Lua::FunctionRef& function, const std::vector<Reflection::Value>& arguments
)
{
	std::unique_ptr<std::vector<Reflection::Value>> result;

	call(
		function,
		[&arguments](lua_State* thread) { return pushArguments(arguments, thread); },
		[&result](lua_State* thread, unsigned int returnCount) { readResults(result, thread, returnCount); }
	);

	return result;
}

std::unique_ptr<std::vector<Reflection::Value>> ScriptContext::executeInNewThread(
	Security::Identities identity, const char* script, const char* name, const std::vector<Reflection::Value>& arguments
)
{
	std::unique_ptr<std::vector<Reflection::Value>> result;

	executeInNewThread(
		identity,
		script,
		name,
		[&arguments](lua_State* thread) { return pushArguments(arguments, thread); },
		[&result](lua_State* thread, unsigned int returnCount) { readResults(result, thread, returnCount); }
	);

	return result;
}

void ScriptContext::onEvent(const RunService* source, Heartbeat event)
{
	if (std::chrono::floor<std::chrono::seconds>(std::chrono::steady_clock::now()) >= nextPendingScripts) {
		startPendingScripts();
		nextPendingScripts =
			std::chrono::floor<std::chrono::seconds>(std::chrono::steady_clock::now()) + std::chrono::seconds(1);
	}

	if (yieldEvent) {
		yieldEvent->resume(event);
	}

	if (globalState) {
		lua_gc(globalState, LUA_GCSTEP, 1);
		releaseGarbage();
	}
}

} // namespace RBX

template void RBX::Lua::SharedPtrBridge<RBX::Reflection::DescribedBase>::push(
	lua_State* L, std::shared_ptr<RBX::Reflection::DescribedBase> instance
);

template void RBX::Lua::SharedPtrBridge<RBX::Reflection::SignalInstance>::push(
	lua_State* L, std::shared_ptr<RBX::Reflection::SignalInstance> instance
);

template const RBX::FactoryProduct<RBX::DebugSettings, RBX::GlobalSettings::Item, RBX::sDebugSettings>::Creator
	RBX::FactoryProduct<RBX::DebugSettings, RBX::GlobalSettings::Item, RBX::sDebugSettings>::creator;

template const RBX::Name& RBX::Name::doDeclare<RBX::Stats::sStatsItem>();
template const RBX::Name& RBX::Name::doDeclare<RBX::Stats::sStats>();
template const RBX::Name& RBX::Name::doDeclare<RBX::sDebugSettings>();
template void RBX::Name::callDoDeclare<RBX::Stats::sStatsItem>();
template void RBX::Name::callDoDeclare<RBX::Stats::sStats>();
template void RBX::Name::callDoDeclare<RBX::sDebugSettings>();

template class RBX::FactoryProduct<RBX::ScriptContext, RBX::Instance, RBX::sScriptContext>;
template class RBX::Reflection::Described<
	RBX::ScriptContext,
	RBX::sScriptContext,
	RBX::FactoryProduct<RBX::ScriptContext, RBX::Instance, RBX::sScriptContext>>;
template class RBX::DescribedCreatable<RBX::ScriptContext, RBX::Instance, RBX::sScriptContext>;
