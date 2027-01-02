# Writes the pages of docs/manual into a C++ file, as bytes, because MSVC limits how long a string may be.
# cmake -DOUT=file.cpp -DDIR=docs/manual -P embed_manual.cmake
file(GLOB pages "${DIR}/*.md")
list(SORT pages)
set(arrays "")
set(table "")
set(n 0)
foreach(page IN LISTS pages)
    get_filename_component(name "${page}" NAME)
    file(READ "${page}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" bytes "${bytes}")
    string(APPEND arrays "const unsigned char p${n}[] = {\n${bytes}0};\n")
    string(APPEND table "    {\"${name}\", p${n}, sizeof(p${n}) - 1u},\n")
    math(EXPR n "${n} + 1")
endforeach()
file(WRITE "${OUT}" "// Made from docs/manual by cmake/embed_manual.cmake.
#include \"state/Manual.hpp\"

namespace melovio::manual {
namespace {
${arrays}}
extern const Source kSources[] = {
${table}};
extern const std::size_t kSourceCount = ${n}u;
} // namespace melovio::manual
")
