#pragma once
// Compiled shaders are kept on disk (%LOCALAPPDATA%\Stager\ShaderCache) so only the first launch after
// a change to the shader source pays for compiling them. Safe to call from any thread.
#include <string>
#include <vector>

namespace shadercache {

// Compiles src (entry, target, flags), or loads the copy compiled last time. false + error on failure.
bool compile(const char* src, const char* entry, const char* target, unsigned flags,
             std::vector<char>& out, std::string& error);

}
