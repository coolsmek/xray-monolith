#include "stdafx.h"
#include "vk_ShaderPath.h"
#include <algorithm>
#include <set>
#include <string>

static u64 vk_fnv1a64(const void* data, size_t len, u64 h)
{
    const u8* p = static_cast<const u8*>(data);
    for (size_t i = 0; i < len; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

bool vk_ShaderOverrideExists(LPCSTR rel)
{
    string_path vkRel;
    strconcat(sizeof(vkRel), vkRel, VK_SHADER_OVERRIDE_DIR, rel);
    return FS.exist("$game_shaders$", vkRel) != nullptr;
}

static void vk_LogOverrideOnce(LPCSTR rel)
{
    static xrCriticalSection s_lock;
    static std::set<std::string> s_logged;

    std::string key(rel);
    std::transform(key.begin(), key.end(), key.begin(), [](char c) { return (char)tolower((unsigned char)c); });

    xrCriticalSectionGuard guard(s_lock);
    if (s_logged.insert(key).second)
        Msg("* [VK Shader] using override %s%s", VK_SHADER_OVERRIDE_DIR, rel);
}

void vk_ResolveShaderRel(string_path& out, LPCSTR rel)
{
    if (vk_ShaderOverrideExists(rel))
    {
        strconcat(sizeof(out), out, VK_SHADER_OVERRIDE_DIR, rel);
        vk_LogOverrideOnce(rel);
        return;
    }
    strconcat(sizeof(out), out, ::Render->getShaderPath(), rel);
}

IReader* vk_OpenShaderSource(LPCSTR rel, string_path& outRel)
{
    vk_ResolveShaderRel(outRel, rel);
    return FS.r_open("$game_shaders$", outRel);
}

u64 vk_ShaderOverrideHash()
{
    static const u64 s_hash = []() -> u64
    {
        u64 h = 14695981039346656037ULL;
        xr_vector<LPSTR>* files = FS.file_list_open("$game_shaders$", VK_SHADER_OVERRIDE_DIR, FS_ListFiles);
        if (!files)
            return h;

        xr_vector<std::string> names;
        for (LPSTR n : *files)
        {
            std::string s(n);
            std::transform(s.begin(), s.end(), s.begin(), [](char c) { return (char)tolower((unsigned char)c); });
            names.push_back(s);
        }
        FS.file_list_close(files);
        std::sort(names.begin(), names.end());

        for (const std::string& n : names)
        {
            h = vk_fnv1a64(n.c_str(), n.size() + 1, h);
            string_path rel;
            strconcat(sizeof(rel), rel, VK_SHADER_OVERRIDE_DIR, n.c_str());
            if (IReader* R = FS.r_open("$game_shaders$", rel))
            {
                h = vk_fnv1a64(R->pointer(), R->length(), h);
                FS.r_close(R);
            }
        }
        Msg("* [VK Shader] %u override file(s) in shaders\\%s, cache salt %016llx",
            (u32)names.size(), VK_SHADER_OVERRIDE_DIR, (unsigned long long)h);
        return h;
    }();
    return s_hash;
}
