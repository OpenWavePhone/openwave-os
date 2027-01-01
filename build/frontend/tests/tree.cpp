#include "tree.h"

void Tree::change(const std::string &file, const std::string &before, const std::string &after) const
{
    const std::string text = read(source / file);
    CHECK(has(text, before));
    put(file, replace(text, before, after));
}

void Tree::git_in(const Path &folder, Words words)
{
    words.insert(words.begin(), {"git", "-C", folder, "-c", "user.name=test", "-c", "user.email=test@example.invalid", "-c", "protocol.file.allow=always",
                                 "-c", "commit.gpgsign=false"});
    const Said said = ask({.words = words});
    if (said.code)
        fail(join(words, " ") + ": " + said.errors);
}

void Tree::new_repository(const Path &folder)
{
    git_in(folder, {"init", "-q", "-b", "main"});
    git_in(folder, {"add", "-A"});
    git_in(folder, {"commit", "-q", "-m", "first"});
}

Tree::Tree(bool with_git)
{
    needs({"git"});
    put(".gn", "buildconfig = \"//BUILDCONFIG.gn\"\nscript_executable = \"bash\"\n");
    put("BUILDCONFIG.gn", "import(\"//gnlib/clang_toolchain.gni\")\nimport(\"//templates/module.gni\")\nset_default_toolchain(\"//:tc\")\n");
    put("gnlib/clang_toolchain.gni", read(root() / "build/toolchain/clang_toolchain.gni"));
    put("templates/module.gni", read(root() / "build/templates/module.gni"));
    put("modules/BUILD.gn", read(root() / "build/modules/BUILD.gn"));
    put("BUILD.gn", R"(import("//gnlib/clang_toolchain.gni")
clang_toolchain("tc") {
  side = "host"
  cc = "cc"
  cxx = "c++"
  ar = "ar"
  toolchain_args = {
  }
}
group("default") {
  deps = [ "//modules" ]
}
)");
    put("app/BUILD.gn", R"(openwave_module("app") {
  deps = [ ":appexe" ]
}

executable("appexe") {
  sources = [ "main.c", "util.c" ]
}
)");
    put("app/main.c", "#include \"util.h\"\nint main(void) { return util(); }\n");
    put("app/util.c", "#include \"util.h\"\nint util(void) { return 0; }\n");
    put("app/util.h", "int util(void);\n");
    put("helper/BUILD.gn", "group(\"helper\") {\n}\n");
    put(".gitignore", "out/\n");
    if (with_git)
        new_repository(source);
}
