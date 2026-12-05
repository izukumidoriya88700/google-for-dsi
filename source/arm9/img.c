#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_GIF
#define STBI_NO_BMP
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_TGA
#define STBI_NO_HDR
#define STBI_MALLOC malloc
#define STBI_REALLOC realloc
#define STBI_FREE free
#include <stdlib.h>
#include "stb_image.h"

// hook used by gfx.c: decode an in-memory jpeg/png into RGBA
unsigned char* stbi_load_from_memory_cb(const unsigned char* buffer, int len,
                                        int* x, int* y) {
    int comp;
    return stbi_load_from_memory(buffer, len, x, y, &comp, 4);
}
