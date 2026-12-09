#include "script/ThreadRef.h"

#include "lua/LuaBridge.h"
#include "reflection/type.h"

#include <lua.h>

namespace RBX {
namespace Lua {

std::shared_ptr<std::recursive_mutex> ThreadRef::syncSingleton(new std::recursive_mutex());

void ThreadRef::addRef()
{
	if (L != nullptr) {
		lua_pushthread(L);

		threadId = lua_ref(L, -1);
		lua_pop(L, 1);
	}
}

void ThreadRef::addToNode()
{
	if (node != nullptr) {
		ThreadRef* first = node->first;

		if (first != nullptr) {
			next = first;
			first->previous = this;
		}
		else {
			next = nullptr;
		}

		previous = nullptr;
		node->first = this;
	}
}

void ThreadRef::removeRef()
{
	if (L != nullptr) {
		lua_unref(L, threadId);

		threadId = 0;
		L = nullptr;
	}
}

void ThreadRef::removeFromNode()
{
	if (node != nullptr) {
		if (next != nullptr) {
			next->previous = previous;
		}

		if (previous != nullptr) {
			previous->next = next;
		}

		if (node->first == this) {
			node->first = next;
		}

		next = nullptr;
		previous = nullptr;
		node = nullptr;
	}
}

void lua_pushfunction(lua_State* L, const FunctionRef& function)
{
	lua_rawgeti(L, LUA_REGISTRYINDEX, function.functionId);
}

void FunctionRef::removeRef()
{
	if (functionId != 0 && thread() != nullptr) {
		lua_unref(thread(), functionId);

		functionId = 0;
	}

	ThreadRef::removeRef();
}

std::shared_ptr<ThreadRef::Node> ThreadRef::Node::get(lua_State* thread)
{
	return ThreadData::get(thread)->node;
}

} // namespace Lua

namespace Reflection {

template <>
const Type& Type::singleton<Lua::FunctionRef>()
{
	static Type type("Function", typeid(Lua::FunctionRef));

	return type;
}

} // namespace Reflection

namespace Lua {

ThreadRef::ThreadRef(lua_State* L)
	: sync(syncSingleton), node(nullptr), previous(nullptr), next(nullptr), L(L), threadId(0)
{
	std::scoped_lock lock(*sync);

	node = Node::get(L).get();

	addToNode();

	addRef();
}

ThreadRef::ThreadRef(const ThreadRef& other) : sync(syncSingleton), node(other.node), L(other.L)
{
	std::scoped_lock lock(*sync);

	addRef();

	addToNode();
}

void ThreadRef::reset()
{
	std::scoped_lock lock(*sync);

	removeFromNode();

	removeRef();
}

ThreadRef& ThreadRef::operator=(const ThreadRef& other)
{
	if (L != other.L) {
		std::scoped_lock lock(*sync);

		removeRef();

		L = other.L;

		addRef();
	}

	if (node != other.node) {
		std::scoped_lock lock(*sync);

		removeFromNode();

		node = other.node;

		addToNode();
	}

	return *this;
}

void ThreadRef::Node::eraseAllRefs()
{
	std::scoped_lock lock(*sync);

	ThreadRef* ref = first;

	while (ref != nullptr) {
		ref->removeRef();
		ref->node = nullptr;

		ref = ref->next;
	}

	first = nullptr;
}

ThreadRef::Node::~Node()
{
	eraseAllRefs();
}

FunctionRef& FunctionRef::operator=(const FunctionRef& other)
{
	if (thread() != nullptr) {
		lua_unref(thread(), functionId);
		functionId = 0;
	}

	ThreadRef::operator=(other);

	if (thread() == nullptr) {
		functionId = 0;
	}
	else {
		lua_rawgeti(thread(), LUA_REGISTRYINDEX, other.functionId);

		functionId = lua_ref(thread(), -1);
		lua_pop(thread(), 1);
	}

	return *this;
}

ThreadRef::~ThreadRef()
{
	reset();
}

FunctionRef::FunctionRef(lua_State* L, int index) : ThreadRef(L)
{
	functionId = lua_ref(L, index);
}

FunctionRef::~FunctionRef()
{
	if (functionId != 0 && thread() != nullptr) {
		lua_unref(thread(), functionId);
	}
}

FunctionRef::FunctionRef(const FunctionRef& other) : ThreadRef(other)
{
	if (thread() == nullptr) {
		functionId = 0;
	}
	else {
		lua_rawgeti(thread(), LUA_REGISTRYINDEX, other.functionId);

		functionId = lua_ref(thread(), -1);
		lua_pop(thread(), 1);
	}
}

FunctionRef lua_tofunction(lua_State* L, int index)
{
	return FunctionRef(L, index);
}

} // namespace Lua

namespace Reflection {

template <>
Lua::FunctionRef& Value::convert<Lua::FunctionRef>()
{
	if (isType<void>()) {
		value = Lua::FunctionRef();
		_type = &Type::singleton<Lua::FunctionRef>();
	}

	if (Lua::FunctionRef* function = std::any_cast<Lua::FunctionRef>(&value)) {
		return *function;
	}

	throw std::runtime_error("Unable to cast value to RBX::Lua::FunctionRef");
}

} // namespace Reflection

namespace Lua {

std::shared_ptr<ThreadRef::Node> ThreadRef::Node::create(lua_State* thread)
{
	std::shared_ptr<Node>& node = ThreadData::get(thread)->node;

	node = std::shared_ptr<Node>(new Node());

	return node;
}

} // namespace Lua
} // namespace RBX
