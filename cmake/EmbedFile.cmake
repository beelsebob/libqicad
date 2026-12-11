# Writes the bytes of INPUT to OUTPUT as a C++ source defining the byte
# array qicad::detail::<SYMBOL> and its size <SYMBOL>Size.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" length)
math(EXPR size "${length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}" "// Generated from ${INPUT}; do not edit.\n#include <cstddef>\n\nnamespace qicad::detail {\n    extern const unsigned char ${SYMBOL}[];\n    extern const std::size_t ${SYMBOL}Size;\n    const unsigned char ${SYMBOL}[] = {\n${bytes}};\n    const std::size_t ${SYMBOL}Size = ${size};\n}\n")
