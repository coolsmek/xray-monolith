#pragma once

// VK shader override directory, relative to $game_shaders$.
// xrRenderVK resolves every shader source / include / .s script in shaders\vk\ first and
// falls back to the shared r3 folder (::Render->getShaderPath()), so VK-only edits never
// reach the DX11 renderer, which reads shaders\r3\ only.
#define VK_SHADER_OVERRIDE_DIR "vk\\"

// True if $game_shaders$\vk\<rel> exists.
bool vk_ShaderOverrideExists(LPCSTR rel);

// Resolves <rel> (e.g. "water.ps", "shared\\common.h") to a path relative to $game_shaders$:
// "vk\\<rel>" if overridden, otherwise "<getShaderPath()><rel>". Logs each override once.
void vk_ResolveShaderRel(string_path& out, LPCSTR rel);

// Opens <rel> via vk_ResolveShaderRel. outRel receives the resolved $game_shaders$-relative path.
// Returns nullptr if the file does not exist.
IReader* vk_OpenShaderSource(LPCSTR rel, string_path& outRel);

// FNV-1a hash of all files under $game_shaders$\vk\ (names + contents), computed once.
// Salts the SPIR-V disk cache key, because included files are not part of the key.
u64 vk_ShaderOverrideHash();
