// stb_image (JPEG, PNG and BMP, from memory) and stb_truetype, in a file of their own so xsdk's strict warnings stay on for the
// rest. Both are public domain; stb_truetype is used only on the fonts shipped beside the dashboard.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_GIF
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_TGA
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 8192
#include "stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
