set_xmakever("3.0.0")
set_project("CreationMenuOverhaul")
set_version("0.6.7")
set_arch("x64")
set_languages("c++23")
add_rules("mode.release")
includes("external/commonlibsf")

target("CreationMenuOverhaul")
    add_rules("commonlibsf.plugin", {
        name = "Creation Menu Overhaul",
        author = "JerKnuts",
        description = "Compact Starfield Creations layouts for standard and ultrawide displays"
    })
    add_files("src/CreationsMenu.cpp")

