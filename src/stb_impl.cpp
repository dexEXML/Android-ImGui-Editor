// stb_image 的实现单元：只编 PNG / JPEG / BMP，省体积也省心
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO_WRITE
#include "../third_party/stb_image.h"
