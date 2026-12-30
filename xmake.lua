set_project("fABsPunchyMoves")
local version = "0.2.0-beta.2.dev.1"
set_version(version)
add_rules("mode.debug", "mode.release")
set_runtimes("MD")
option("target_type")
    set_default("client")
    set_values("client")
option_end()

local sdk = os.getenv("PUNCHY_MOVES_LOCAL_SDK")
if sdk then
    includes(path.join(sdk, "linkrule.lua"))
    includes(path.join(sdk, "modpacker.lua"))
else
    add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
    add_requires("levilamina 26.60.14", {configs = {target_type = "client"}})
    add_requires("levibuildscript 0.6.1")
end

target("fABsPunchyMoves")
    if os.getenv("PUNCHY_MOVES_TRACE") == "1" then
        add_defines("PUNCHY_MOVES_TRACE")
    end
    add_defines('PUNCHY_MOVES_BUILD="' .. version .. '"')
    local prefix = sdk and "" or "@levibuildscript/"
    add_rules(prefix .. "linkrule")
    add_rules(prefix .. "modpacker", {modName = "fABsPunchyMoves", modVersion = version})
    if sdk then
        includes(path.join(sdk, "client.lua"))
    else
        add_packages("levilamina")
    end
    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        set_exceptions("none") -- To avoid conflicts with /EHa.
        add_cxflags( "/EHa", "/utf-8", "/W4", "/w44265", "/w44289", "/w44296", "/w45263", "/w44738", "/w45204")
        add_cxflags(
            "/EHs",
            "-Wno-microsoft-cast",
            "-Wno-invalid-offsetof",
            "-Wno-c++2b-extensions",
            "-Wno-microsoft-include",
            "-Wno-overloaded-virtual",
            "-Wno-ignored-qualifiers",
            "-Wno-missing-field-initializers",
            "-Wno-potentially-evaluated-expression",
            "-Wno-pragma-system-header-outside-header",
            {tools = {"clang_cl"}}
        )
        set_toolchains("clang-cl")
    end
    add_syslinks("user32")
    set_kind("shared")
    add_shflags("/PDBALTPATH:fABsPunchyMoves.pdb", {force = true})
    set_languages("c++20")
    set_symbols("debug")
    add_headerfiles("src/**.h")
    add_files("src/**.cpp")
    add_includedirs("src")
    after_build(function (target)
        os.cp(path.join(os.projectdir(), "icon.png"),
              path.join(os.projectdir(), "bin", target:name(), "icon.png"))
    end)
