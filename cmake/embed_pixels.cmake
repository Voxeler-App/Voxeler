# cmake -DFROM=file -DTO=header -DNAME=identifier -P embed_pixels.cmake
file(READ "${FROM}" pixels HEX)
string(LENGTH "${pixels}" digits)
math(EXPR size "${digits} / 2")
string(REGEX REPLACE "(..)" "0x\\1," pixels "${pixels}")
file(WRITE "${TO}" "#pragma once\n\n#include <array>\n\nnamespace vxl {\n\ninline constexpr std::array<unsigned char, ${size}> ${NAME}{${pixels}};\n\n}  // namespace vxl\n")
