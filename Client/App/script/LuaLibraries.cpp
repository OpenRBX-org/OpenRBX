#include "script/LuaLibraries.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <memory>
#include <string>

namespace RBX::Lua {

int loadBuffer(lua_State* L, const char* buffer, size_t size, const char* chunkname)
{
	size_t bytecodeSize = 0;
	char* bytecode = luau_compile(buffer, size, nullptr, &bytecodeSize);

	int status = luau_load(L, chunkname, bytecode, bytecodeSize, 0);
	free(bytecode);

	return status;
}

int loadFile(lua_State* L, const std::string& fileName)
{
	std::unique_ptr<FILE, int (*)(FILE*)> file(fopen(fileName.c_str(), "rb"), fclose);
	if (!file) {
		lua_pushfstring(L, "cannot open %s: %s", fileName.c_str(), strerror(errno));
		return LUA_ERRRUN;
	}

	std::string source;
	char buffer[BUFSIZ];
	while (size_t size = fread(buffer, 1, sizeof(buffer), file.get())) {
		source.append(buffer, size);
	}

	if (ferror(file.get())) {
		lua_pushfstring(L, "cannot read %s: %s", fileName.c_str(), strerror(errno));
		return LUA_ERRRUN;
	}

	if (!source.empty() && source[0] == '#') {
		source.erase(0, source.find('\n'));
	}

	std::string chunkname = "@" + fileName;
	return loadBuffer(L, source.data(), source.size(), chunkname.c_str());
}

namespace {

int loadResult(lua_State* L, int status)
{
	if (status == 0) {
		return 1;
	}

	lua_pushnil(L);
	lua_insert(L, -2);
	return 2;
}

int loadstring(lua_State* L)
{
	size_t size;
	const char* source = luaL_checklstring(L, 1, &size);
	const char* chunkname = luaL_optstring(L, 2, source);

	return loadResult(L, loadBuffer(L, source, size, chunkname));
}

int load(lua_State* L)
{
	std::string chunkname = luaL_optstring(L, 2, "=(load)");
	luaL_checktype(L, 1, LUA_TFUNCTION);

	std::string source;
	for (;;) {
		lua_pushvalue(L, 1);
		if (lua_pcall(L, 0, 1, 0) != 0) {
			return loadResult(L, LUA_ERRRUN);
		}

		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			break;
		}

		if (!lua_isstring(L, -1)) {
			lua_pop(L, 1);
			luaL_where(L, 1);
			lua_pushliteral(L, "reader function must return a string");
			lua_concat(L, 2);
			return loadResult(L, LUA_ERRRUN);
		}

		size_t size;
		const char* piece = lua_tolstring(L, -1, &size);
		if (size == 0) {
			lua_pop(L, 1);
			break;
		}

		source.append(piece, size);
		lua_pop(L, 1);
	}

	return loadResult(L, loadBuffer(L, source.data(), source.size(), chunkname.c_str()));
}

int collectgarbage(lua_State* L)
{
	static const char* const options[] = {
		"stop", "restart", "collect", "count", "step", "setpause", "setstepmul", nullptr
	};
	static const int optionCodes[] = {
		LUA_GCSTOP, LUA_GCRESTART, LUA_GCCOLLECT, LUA_GCCOUNT, LUA_GCSTEP, LUA_GCSETGOAL, LUA_GCSETSTEPMUL
	};

	int option = optionCodes[luaL_checkoption(L, 1, "collect", options)];
	int data = luaL_optinteger(L, 2, 0);

	int result = lua_gc(L, option, data);

	switch (option) {
	case LUA_GCCOUNT:
		lua_pushnumber(L, result + lua_gc(L, LUA_GCCOUNTB, 0) / 1024.0);
		return 1;

	case LUA_GCSTEP:
		lua_pushboolean(L, result);
		return 1;

	default:
		lua_pushnumber(L, result);
		return 1;
	}
}

} // namespace

void openBaseExtras(lua_State* L)
{
	lua_pushcfunction(L, collectgarbage, "collectgarbage");
	lua_setglobal(L, "collectgarbage");

	lua_pushcfunction(L, load, "load");
	lua_setglobal(L, "load");

	lua_pushcfunction(L, loadstring, "loadstring");
	lua_setglobal(L, "loadstring");
}

namespace {

const char* const fileHandle = "FILE*";

enum
{
	inputFile = 1,
	outputFile = 2
};

const char* const fileNames[] = {"input", "output"};

struct File
{
	FILE* file;
	bool pipe;
};

int closeStream(FILE* file, bool pipe)
{
	if (pipe) {
#ifdef _WIN32
		return _pclose(file) != -1;
#else
		return pclose(file) != -1;
#endif
	}

	return fclose(file) == 0;
}

void destroyFile(lua_State*, void* data)
{
	File* handle = static_cast<File*>(data);

	if (handle->file != nullptr && handle->file != stdin && handle->file != stdout && handle->file != stderr) {
		closeStream(handle->file, handle->pipe);
	}
}

int pushResult(lua_State* L, bool ok, const char* fileName)
{
	int error = errno;

	if (ok) {
		lua_pushboolean(L, 1);
		return 1;
	}

	lua_pushnil(L);
	if (fileName != nullptr) {
		lua_pushfstring(L, "%s: %s", fileName, strerror(error));
	}
	else {
		lua_pushfstring(L, "%s", strerror(error));
	}
	lua_pushinteger(L, error);
	return 3;
}

void fileError(lua_State* L, int arg, const char* fileName)
{
	lua_pushfstring(L, "%s: %s", fileName, strerror(errno));
	luaL_argerror(L, arg, lua_tostring(L, -1));
}

File* toHandle(lua_State* L)
{
	return static_cast<File*>(luaL_checkudata(L, 1, fileHandle));
}

FILE* toFile(lua_State* L)
{
	File* handle = toHandle(L);
	if (handle->file == nullptr) {
		luaL_error(L, "attempt to use a closed file");
	}
	return handle->file;
}

File* newFile(lua_State* L, bool pipe)
{
	File* handle = static_cast<File*>(lua_newuserdatadtor(L, sizeof(File), destroyFile));
	handle->file = nullptr;
	handle->pipe = pipe;

	luaL_getmetatable(L, fileHandle);
	lua_setmetatable(L, -2);

	return handle;
}

int closeFile(lua_State* L)
{
	File* handle = toHandle(L);

	if (handle->file == stdin || handle->file == stdout || handle->file == stderr) {
		lua_pushnil(L);
		lua_pushliteral(L, "cannot close standard file");
		return 2;
	}

	bool ok = closeStream(handle->file, handle->pipe);
	handle->file = nullptr;

	return pushResult(L, ok, nullptr);
}

int ioType(lua_State* L)
{
	luaL_checkany(L, 1);

	void* data = lua_touserdata(L, 1);
	lua_getfield(L, LUA_REGISTRYINDEX, fileHandle);

	if (data == nullptr || !lua_getmetatable(L, 1) || !lua_rawequal(L, -2, -1)) {
		lua_pushnil(L);
	}
	else if (static_cast<File*>(data)->file == nullptr) {
		lua_pushliteral(L, "closed file");
	}
	else {
		lua_pushliteral(L, "file");
	}
	return 1;
}

int ioClose(lua_State* L)
{
	if (lua_isnone(L, 1)) {
		lua_rawgeti(L, LUA_ENVIRONINDEX, outputFile);
	}

	toFile(L);
	return closeFile(L);
}

int fileToString(lua_State* L)
{
	FILE* file = toHandle(L)->file;

	if (file == nullptr) {
		lua_pushliteral(L, "file (closed)");
	}
	else {
		lua_pushfstring(L, "file (%p)", file);
	}
	return 1;
}

int ioOpen(lua_State* L)
{
	const char* fileName = luaL_checkstring(L, 1);
	const char* mode = luaL_optstring(L, 2, "r");

	File* handle = newFile(L, false);
	handle->file = fopen(fileName, mode);

	return handle->file == nullptr ? pushResult(L, false, fileName) : 1;
}

int ioPopen(lua_State* L)
{
	const char* command = luaL_checkstring(L, 1);
	const char* mode = luaL_optstring(L, 2, "r");

	File* handle = newFile(L, true);
#ifdef _WIN32
	handle->file = _popen(command, mode);
#else
	handle->file = popen(command, mode);
#endif

	return handle->file == nullptr ? pushResult(L, false, command) : 1;
}

int ioTmpfile(lua_State* L)
{
	File* handle = newFile(L, false);
	handle->file = tmpfile();

	return handle->file == nullptr ? pushResult(L, false, nullptr) : 1;
}

FILE* getIoFile(lua_State* L, int index)
{
	lua_rawgeti(L, LUA_ENVIRONINDEX, index);

	FILE* file = static_cast<File*>(lua_touserdata(L, -1))->file;
	if (file == nullptr) {
		luaL_error(L, "standard %s file is closed", fileNames[index - 1]);
	}
	return file;
}

int setIoFile(lua_State* L, int index, const char* mode)
{
	if (!lua_isnoneornil(L, 1)) {
		const char* fileName = lua_tostring(L, 1);
		if (fileName != nullptr) {
			File* handle = newFile(L, false);
			handle->file = fopen(fileName, mode);
			if (handle->file == nullptr) {
				fileError(L, 1, fileName);
			}
		}
		else {
			toFile(L);
			lua_pushvalue(L, 1);
		}
		lua_rawseti(L, LUA_ENVIRONINDEX, index);
	}

	lua_rawgeti(L, LUA_ENVIRONINDEX, index);
	return 1;
}

int ioInput(lua_State* L)
{
	return setIoFile(L, inputFile, "r");
}

int ioOutput(lua_State* L)
{
	return setIoFile(L, outputFile, "w");
}

bool readLine(lua_State* L, FILE* file)
{
	std::string line;

	for (int c = getc(file); c != EOF; c = getc(file)) {
		if (c == '\n') {
			lua_pushlstring(L, line.data(), line.size());
			return true;
		}
		line.push_back(static_cast<char>(c));
	}

	lua_pushlstring(L, line.data(), line.size());
	return !line.empty();
}

int linesIterator(lua_State* L)
{
	FILE* file = static_cast<File*>(lua_touserdata(L, lua_upvalueindex(1)))->file;
	if (file == nullptr) {
		luaL_error(L, "file is already closed");
	}

	bool success = readLine(L, file);
	if (ferror(file)) {
		luaL_error(L, "%s", strerror(errno));
	}

	if (success) {
		return 1;
	}

	if (lua_toboolean(L, lua_upvalueindex(2))) {
		lua_settop(L, 0);
		lua_pushvalue(L, lua_upvalueindex(1));
		closeFile(L);
	}
	return 0;
}

void pushLines(lua_State* L, int index, bool close)
{
	lua_pushvalue(L, index);
	lua_pushboolean(L, close);
	lua_pushcclosure(L, linesIterator, "lines", 2);
}

int fileLines(lua_State* L)
{
	toFile(L);
	pushLines(L, 1, false);
	return 1;
}

int ioLines(lua_State* L)
{
	if (lua_isnoneornil(L, 1)) {
		lua_rawgeti(L, LUA_ENVIRONINDEX, inputFile);
		return fileLines(L);
	}

	const char* fileName = luaL_checkstring(L, 1);
	File* handle = newFile(L, false);
	handle->file = fopen(fileName, "r");
	if (handle->file == nullptr) {
		fileError(L, 1, fileName);
	}

	pushLines(L, lua_gettop(L), true);
	return 1;
}

bool readNumber(lua_State* L, FILE* file)
{
	double number;
	if (fscanf(file, "%lf", &number) != 1) {
		return false;
	}

	lua_pushnumber(L, number);
	return true;
}

bool testEof(lua_State* L, FILE* file)
{
	int c = getc(file);
	ungetc(c, file);
	lua_pushliteral(L, "");
	return c != EOF;
}

bool readChars(lua_State* L, FILE* file, size_t count)
{
	std::string chars;
	char buffer[BUFSIZ];

	size_t requested;
	size_t read;

	do {
		requested = count < sizeof(buffer) ? count : sizeof(buffer);
		read = fread(buffer, 1, requested, file);
		chars.append(buffer, read);
		count -= read;
	} while (count > 0 && read == requested);

	lua_pushlstring(L, chars.data(), chars.size());
	return count == 0 || !chars.empty();
}

int readValues(lua_State* L, FILE* file, int first)
{
	int nargs = lua_gettop(L) - 1;
	bool success;
	int n;

	clearerr(file);

	if (nargs == 0) {
		success = readLine(L, file);
		n = first + 1;
	}
	else {
		luaL_checkstack(L, nargs + LUA_MINSTACK, "too many arguments");
		success = true;

		for (n = first; nargs-- && success; n++) {
			if (lua_type(L, n) == LUA_TNUMBER) {
				size_t count = static_cast<size_t>(lua_tointeger(L, n));
				success = count == 0 ? testEof(L, file) : readChars(L, file, count);
			}
			else {
				const char* format = lua_tostring(L, n);
				luaL_argcheck(L, format != nullptr && format[0] == '*', n, "invalid option");

				switch (format[1]) {
				case 'n':
					success = readNumber(L, file);
					break;

				case 'l':
					success = readLine(L, file);
					break;

				case 'a':
					readChars(L, file, ~size_t(0));
					success = true;
					break;

				default:
					luaL_argerror(L, n, "invalid format");
				}
			}
		}
	}

	if (ferror(file)) {
		return pushResult(L, false, nullptr);
	}

	if (!success) {
		lua_pop(L, 1);
		lua_pushnil(L);
	}

	return n - first;
}

int ioRead(lua_State* L)
{
	return readValues(L, getIoFile(L, inputFile), 1);
}

int fileRead(lua_State* L)
{
	return readValues(L, toFile(L), 2);
}

int writeValues(lua_State* L, FILE* file, int arg)
{
	int nargs = lua_gettop(L) - 1;
	bool status = true;

	for (; nargs--; arg++) {
		if (lua_type(L, arg) == LUA_TNUMBER) {
			status = status && fprintf(file, "%.14g", lua_tonumber(L, arg)) > 0;
		}
		else {
			size_t size;
			const char* text = luaL_checklstring(L, arg, &size);
			status = status && fwrite(text, 1, size, file) == size;
		}
	}

	return pushResult(L, status, nullptr);
}

int ioWrite(lua_State* L)
{
	return writeValues(L, getIoFile(L, outputFile), 1);
}

int fileWrite(lua_State* L)
{
	return writeValues(L, toFile(L), 2);
}

int fileSeek(lua_State* L)
{
	static const int modes[] = {SEEK_SET, SEEK_CUR, SEEK_END};
	static const char* const modeNames[] = {"set", "cur", "end", nullptr};

	FILE* file = toFile(L);
	int mode = luaL_checkoption(L, 2, "cur", modeNames);
	long offset = static_cast<long>(luaL_optnumber(L, 3, 0));

	if (fseek(file, offset, modes[mode]) != 0) {
		return pushResult(L, false, nullptr);
	}

	lua_pushnumber(L, static_cast<double>(ftell(file)));
	return 1;
}

int fileSetvbuf(lua_State* L)
{
	static const int modes[] = {_IONBF, _IOFBF, _IOLBF};
	static const char* const modeNames[] = {"no", "full", "line", nullptr};

	FILE* file = toFile(L);
	int mode = luaL_checkoption(L, 2, nullptr, modeNames);
	int size = luaL_optinteger(L, 3, BUFSIZ);

	return pushResult(L, setvbuf(file, nullptr, modes[mode], size) == 0, nullptr);
}

int ioFlush(lua_State* L)
{
	return pushResult(L, fflush(getIoFile(L, outputFile)) == 0, nullptr);
}

int fileFlush(lua_State* L)
{
	return pushResult(L, fflush(toFile(L)) == 0, nullptr);
}

const luaL_Reg ioLibrary[] = {
	{"close", ioClose},
	{"flush", ioFlush},
	{"input", ioInput},
	{"lines", ioLines},
	{"open", ioOpen},
	{"output", ioOutput},
	{"popen", ioPopen},
	{"read", ioRead},
	{"tmpfile", ioTmpfile},
	{"type", ioType},
	{"write", ioWrite},
	{nullptr, nullptr},
};

const luaL_Reg fileMethods[] = {
	{"close", ioClose},
	{"flush", fileFlush},
	{"lines", fileLines},
	{"read", fileRead},
	{"seek", fileSeek},
	{"setvbuf", fileSetvbuf},
	{"write", fileWrite},
	{"__tostring", fileToString},
	{nullptr, nullptr},
};

void createStandardFile(lua_State* L, FILE* file, int index, const char* name)
{
	newFile(L, false)->file = file;

	if (index > 0) {
		lua_pushvalue(L, -1);
		lua_rawseti(L, LUA_ENVIRONINDEX, index);
	}

	lua_setfield(L, -2, name);
}

} // namespace

int openIoLibrary(lua_State* L)
{
	luaL_newmetatable(L, fileHandle);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");
	luaL_register(L, nullptr, fileMethods);
	lua_setreadonly(L, -1, true);
	lua_pop(L, 1);

	lua_createtable(L, 2, 0);
	lua_replace(L, LUA_ENVIRONINDEX);

	lua_newtable(L);
	luaL_register(L, nullptr, ioLibrary);

	createStandardFile(L, stdin, inputFile, "stdin");
	createStandardFile(L, stdout, outputFile, "stdout");
	createStandardFile(L, stderr, 0, "stderr");

	lua_setreadonly(L, -1, true);
	return 1;
}

} // namespace RBX::Lua
