#include "script/LuaSignalBridge.h"

#include "reflection/property.h"
#include "reflection/signal.h"
#include "script/Script.h"
#include "script/ScriptContext.h"
#include "script/ThreadRef.h"
#include "util/scopedassign.h"
#include "util/standardout.h"
#include "v8tree/Instance.h"

#include <G3D/format.h>
#include <any>
#include <cstring>
#include <lua.h>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

class WaitScriptSlot : public RBX::Script::Slot
{
public:
	WaitScriptSlot(lua_State* L);

	void operator()(const std::vector<std::any>& arguments);

private:
	RBX::Lua::ThreadRef waitThread;
};

class FunctionScriptSlot : public RBX::Script::Slot
{
public:
	FunctionScriptSlot(lua_State* L, int index);

	void operator()(const std::vector<std::any>& arguments);

private:
	RBX::ScriptContext& context;
	RBX::Lua::FunctionRef function;
	RBX::Lua::ThreadRef cachedSlotThread;
	int executionDepth;
};

namespace RBX::Lua {

template <>
const char* Bridge<Signals::Connection, 1>::className = "RBXScriptConnection";

template <>
const char* Bridge<std::shared_ptr<RBX::Reflection::SignalInstance>, 0>::className = "RBXScriptSignal";

template Signals::Connection* Bridge<Signals::Connection, 1>::pushNewObject<Signals::Connection>(
	lua_State* L, Signals::Connection value
);

template <>
void Bridge<Signals::Connection, 1>::on_newindex(Signals::Connection& value, const char* name, lua_State* L)
{
	throw std::runtime_error(G3D::format("%s cannot be assigned to", name));
}

template <>
void Bridge<std::shared_ptr<RBX::Reflection::SignalInstance>, 0>::on_newindex(
	std::shared_ptr<RBX::Reflection::SignalInstance>& value, const char* name, lua_State* L
)
{
	if (value.get() == nullptr) {
		throw std::runtime_error(G3D::format("The %s event has been deleted", name));
	}

	throw std::runtime_error(G3D::format("%s cannot be assigned to", name));
}

int SignalConnectionBridge::disconnect(lua_State* L)
{
	getObject(L, 1).disconnect();
	return 0;
}

template <>
int Bridge<Signals::Connection, 1>::on_index(const Signals::Connection& value, const char* name, lua_State* L)
{
	if (strcmp(name, "disconnect") == 0) {
		lua_pushcclosure(L, SignalConnectionBridge::disconnect, "disconnect", 0);
		return 1;
	}

	if (strcmp(name, "connected") == 0) {
		lua_pushboolean(L, value.connected());
		return 1;
	}

	throw std::runtime_error(G3D::format("%s is not a valid member", name));
}

} // namespace RBX::Lua

static unsigned int pushArgs(lua_State* L, const std::vector<std::any>& arguments)
{
	for (std::vector<std::any>::const_iterator iter = arguments.begin(), end = arguments.end(); iter != end; ++iter) {
		const std::type_info& type = iter->type();

		if (type == typeid(std::string)) {
			lua_pushstring(L, std::any_cast<std::string>(*iter).c_str());
		}
		else if (type == typeid(int)) {
			lua_pushinteger(L, std::any_cast<int>(*iter));
		}
		else if (type == typeid(unsigned int)) {
			lua_pushinteger(L, std::any_cast<unsigned int>(*iter));
		}
		else if (type == typeid(float)) {
			lua_pushnumber(L, std::any_cast<float>(*iter));
		}
		else if (type == typeid(double)) {
			lua_pushnumber(L, std::any_cast<double>(*iter));
		}
		else if (type == typeid(bool)) {
			lua_pushboolean(L, std::any_cast<bool>(*iter));
		}
		else if (type == typeid(std::shared_ptr<RBX::Instance>)) {
			RBX::Lua::SharedPtrBridge<RBX::Reflection::DescribedBase>::push(
				L, std::any_cast<std::shared_ptr<RBX::Instance>>(*iter)
			);
		}
		else if (type == typeid(const RBX::Reflection::PropertyDescriptor*)) {
			lua_pushstring(L, std::any_cast<const RBX::Reflection::PropertyDescriptor*>(*iter)->name.name.c_str());
		}
		else if (type == typeid(const char*)) {
			lua_pushstring(L, std::any_cast<const char*>(*iter));
		}
		else {
			lua_pushnil(L);
		}
	}

	return arguments.size();
}

void WaitScriptSlot::operator()(const std::vector<std::any>& arguments)
{
	cnction->disconnect();

	lua_State* thread = waitThread.thread();

	if (thread != nullptr) {
		int top = lua_gettop(thread);

		RBX::ScriptContext::getContext(thread).resume(thread, pushArgs(thread, arguments));

		lua_settop(thread, top);
	}
}

void FunctionScriptSlot::operator()(const std::vector<std::any>& arguments)
{
	bool reentrant = executionDepth > 0;
	RBX::ScopedAssign<int> assign(executionDepth, executionDepth + 1);

	if (executionDepth > 6) {
		RBX::StandardOut::singleton()->print(RBX::MESSAGE_ERROR, "maximum event re-entrancy depth exceeded");
		return;
	}

	lua_State* thread = function.thread();

	if (thread == nullptr) {
		cnction->disconnect();
		return;
	}

	lua_State* slotThread = reentrant ? nullptr : cachedSlotThread.thread();
	bool createdThread;

	if (slotThread != nullptr) {
		createdThread = false;
	}
	else {
		slotThread = lua_newthread(thread);

		if (slotThread == nullptr) {
			throw std::runtime_error("lua_newthread failed");
		}

		createdThread = true;
	}

	RBX::Lua::lua_pushfunction(thread, function);

	lua_xmove(thread, slotThread, 1);

	RBX::ScriptContext::Result result = context.resume(slotThread, pushArgs(slotThread, arguments));

	switch (result) {
	case RBX::ScriptContext::Yield:
		if (!reentrant) {
			cachedSlotThread.reset();
		}

		break;

	case RBX::ScriptContext::Error:
		if (!reentrant) {
			cachedSlotThread.reset();
		}

		cnction->disconnect();
		break;
	}

	if (function.thread() == nullptr) {
		cnction->disconnect();
	}

	if (createdThread) {
		if (!reentrant && result == RBX::ScriptContext::Success && function.thread() != nullptr) {
			cachedSlotThread = RBX::Lua::ThreadRef(slotThread);
		}

		lua_settop(thread, -2);
	}

	lua_settop(slotThread, 0);
}

FunctionScriptSlot::FunctionScriptSlot(lua_State* L, int index)
	: context(RBX::ScriptContext::getContext(L)), function(L, index), executionDepth(0)
{
}

WaitScriptSlot::WaitScriptSlot(lua_State* L) : waitThread(L)
{
}

namespace RBX::Lua {

int SignalBridge::wait(lua_State* L)
{
	{
		std::shared_ptr<RBX::Reflection::SignalInstance> si = getObject(L, 1);

		WaitScriptSlot slot(L);

		*slot.cnction = si->connectGeneric(slot, Signals::at_front);

		ThreadData::get(L)->yieldCaptured = true;
	}

	return lua_yield(L, 0);
}

int SignalBridge::connect(lua_State* L)
{
	std::shared_ptr<RBX::Reflection::SignalInstance> si = getObject(L, 1);

	FunctionScriptSlot slot(L, 2);

	*slot.cnction = si->connectGeneric(slot, Signals::at_front);

	SignalConnectionBridge::pushNewObject(L, *slot.cnction);

	return 1;
}

template <>
int Bridge<std::shared_ptr<RBX::Reflection::SignalInstance>, 0>::on_index(
	const std::shared_ptr<RBX::Reflection::SignalInstance>& value, const char* name, lua_State* L
)
{
	if (value.get() == nullptr) {
		throw std::runtime_error(G3D::format("The %s event has been deleted", name));
	}

	if (strcmp(name, "connect") == 0) {
		lua_pushcclosure(L, SignalBridge::connect, "connect", 0);
		return 1;
	}

	if (strcmp(name, "wait") == 0) {
		lua_pushcclosure(L, SignalBridge::wait, "wait", 0);
		return 1;
	}

	if (strcmp(name, "disconnect") == 0) {
		throw std::runtime_error(
			G3D::format("Event:disconnect() has been deprecated. Use connection object returned by connect()")
		);
	}

	throw std::runtime_error(G3D::format("%s is not a valid member", name));
}

} // namespace RBX::Lua
