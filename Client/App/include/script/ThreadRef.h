#ifndef SCRIPT_THREADREF_H
#define SCRIPT_THREADREF_H

#include "lua/LuaBridge.h"
#include "reflection/type.h"
#include "security/SecurityContext.h"

#include <memory>
#include <mutex>

struct lua_State;

namespace RBX {
namespace Lua {

class ThreadRef
{
public:
	class Node
	{
	public:
		static std::shared_ptr<Node> create(lua_State* L);
		static std::shared_ptr<Node> get(lua_State* L);

		void eraseAllRefs();

		~Node();

	private:
		friend class ThreadRef;

		Node() : first(nullptr), sync(syncSingleton) {}

		ThreadRef* first;
		const std::shared_ptr<std::recursive_mutex> sync;
	};

	ThreadRef() : sync(syncSingleton), node(nullptr), previous(nullptr), next(nullptr), L(nullptr), threadId(0) {}

	ThreadRef(const ThreadRef& other);
	ThreadRef(lua_State* L);

	~ThreadRef();

	ThreadRef& operator=(const ThreadRef& other);

	bool operator==(const ThreadRef& other) const;
	bool operator!=(const ThreadRef& other) const;

	void reset();

	bool empty() const;

	lua_State* thread() const { return L; }

protected:
	virtual void removeRef();

private:
	friend class Node;

	void addRef();
	void addToNode();
	void removeFromNode();

	static std::shared_ptr<std::recursive_mutex> syncSingleton;

	const std::shared_ptr<std::recursive_mutex> sync;
	Node* node;
	ThreadRef* previous;
	ThreadRef* next;
	lua_State* L;
	int threadId;
};

class FunctionRef : public ThreadRef
{
public:
	FunctionRef() : functionId(0) {}
	FunctionRef(const FunctionRef& other);
	FunctionRef(lua_State* L, int index);

	~FunctionRef();

	FunctionRef& operator=(const FunctionRef& other);
	bool operator==(const FunctionRef& other) const;
	bool operator!=(const FunctionRef& other) const;

protected:
	void removeRef() override;

private:
	friend void lua_pushfunction(lua_State* L, const FunctionRef& ref);

	int functionId;
};

void lua_pushfunction(lua_State* L, const FunctionRef& ref);

FunctionRef lua_tofunction(lua_State* L, int index);

struct ThreadData
{
	Security::Identities identity = Security::Anonymous;
	bool yieldCaptured = false;
	std::shared_ptr<ThreadRef::Node> node;

	static ThreadData* get(lua_State* L) { return static_cast<ThreadData*>(lua_getthreaddata(L)); }
};

} // namespace Lua

namespace Reflection {

template <>
Lua::FunctionRef& Value::convert<Lua::FunctionRef>();

} // namespace Reflection
} // namespace RBX

#endif // SCRIPT_THREADREF_H
