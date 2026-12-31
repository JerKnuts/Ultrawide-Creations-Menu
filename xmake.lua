set_xmakever("3.0.0")
set_project("CreationMenuOverhaul")
set_version("1.0.0")
set_arch("x64")
set_languages("c++23")
add_rules("mode.release")
includes("external/commonlibsf")

target("CreationMenuOverhaul")
    add_rules("commonlibsf.plugin", {
        name = "Creation Menu Overhaul",
        author = "JerKnuts",
        description = "Compact Starfield Creations layouts for standard and ultrawide displays",
        options = { sig_scanning = true }
    })
    add_files("src/CreationsMenu.cpp")

-- Offline stock-byte check against a Starfield.exe. Not packaged.
target("PatchCheck")
    set_kind("binary")
    set_default(false)
    add_deps("commonlibsf")
    add_files("tools/PatchCheck.cpp")

