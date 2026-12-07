#include <stdio.h>
#include <stdlib.h>

#include "xexpatch.h"

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f)
		return 2;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *data = malloc((size_t)size);
	if (fread(data, 1, (size_t)size, f) != (size_t)size)
		return 2;
	fclose(f);
	if (xex_set_title_id(data, (size_t)size, (uint32_t)strtoul(argv[3], NULL, 16)) != 0)
		return 3;
	f = fopen(argv[2], "wb");
	fwrite(data, 1, (size_t)size, f);
	fclose(f);
	return 0;
}
