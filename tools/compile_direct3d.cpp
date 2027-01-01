// Runs in tools/compile_direct3d.sh: compile_direct3d.exe <profile> < in.hlsl > out.dxbc
#include <windows.h>
#include <d3dcompiler.h>
#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const HMODULE library = LoadLibraryA("Z:\\compiler\\D3DCompiler_47_cor3.dll");
    if (!library) {
        std::fprintf(stderr, "cannot load the compiler (error %lu)\n", GetLastError());
        return 1;
    }
    const auto compile = reinterpret_cast<pD3DCompile>(reinterpret_cast<void*>(GetProcAddress(library, "D3DCompile")));
    const std::string source{std::istreambuf_iterator<char>(std::cin), {}};
    ID3DBlob *code = nullptr, *log = nullptr;
    if (FAILED(compile(source.data(), source.size(), nullptr, nullptr, nullptr, "main", argv[1], D3DCOMPILE_IEEE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &log))) {
        std::fprintf(stderr, "%s\n", log ? static_cast<const char*>(log->GetBufferPointer()) : "no message");
        return 1;
    }
    _setmode(_fileno(stdout), _O_BINARY);
    const size_t size = code->GetBufferSize();
    return std::fwrite(code->GetBufferPointer(), 1, size, stdout) == size && std::fflush(stdout) == 0 ? 0 : 1;
}
