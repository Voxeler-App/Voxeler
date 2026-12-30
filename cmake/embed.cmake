# cmake -DFROM=file -DTO=header -DNAME=identifier -P embed.cmake
file(READ "${FROM}" text)
file(WRITE "${TO}" "#pragma once\n\n#include <string_view>\n\nnamespace vxl {\n\ninline constexpr std::string_view ${NAME} = R\"embedded(${text})embedded\";\n\n}  // namespace vxl\n")
