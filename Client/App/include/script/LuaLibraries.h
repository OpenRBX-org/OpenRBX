#ifndef SCRIPT_LUALIBRARIES_H
#define SCRIPT_LUALIBRARIES_H

#include <cstddef>
#include <string>

struct lua_State;

namespace RBX::Lua {

int loadBuffer(lua_State* L, const char* buffer, size_t size, const char* chunkname);
int loadFile(lua_State* L, const std::string& fileName);

void openBaseExtras(lua_State* L);

int openIoLibrary(lua_State* L);

} // namespace RBX::Lua

#endif // SCRIPT_LUALIBRARIES_H
