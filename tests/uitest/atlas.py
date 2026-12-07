# Do the glyphs still fit above the two rows of icons? font.c's own bake, run on the PC with the dashboard's fonts.
import re, subprocess, glob, os
S = '/tmp/metrodash-work'
src = open(S + '/dash/font.c', encoding='utf-8', errors='replace').read().replace('\r\n', '\n')
fonts = glob.glob('/path/to/**/selawk.ttf', recursive=True) + glob.glob(S + '/**/selawk.ttf', recursive=True)
print('fonts found:', fonts[:2])
if not fonts:
    raise SystemExit(0)
start = src.index('enum {', src.index('#include "stb_truetype.h"'))
bake_end = src.index('\n}\n', src.index('static bool bake(')) + 3
body = src[start:bake_end]
code = '''#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <math.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "font.h"
#include "icons_data.h"
typedef int XsdkTexture, XsdkSamplerState, XsdkShader, XsdkBlendState;
''' + body + '''
static uint8_t *load(const char *p) { FILE *f = fopen(p, "rb"); static uint8_t *d; d = malloc(1 << 22); fread(d, 1, 1 << 22, f); fclose(f); return d; }
int main(int c, char **v) { (void)c; uint8_t *r = load(v[1]), *l = load(v[2]); static uint8_t b[4096 * 1024];
printf("fits 4096x1024: %d (icon rows %d)\\n", bake(b, 4096, 1024, r, l), ICON_ROWS); return 0; }
'''
os.makedirs('/root/atlas', exist_ok=True)
open('/root/atlas/a.c', 'w').write(code)
r = subprocess.run('cd /root/atlas && gcc -O1 -w -I%s/dash a.c -o a -lm' % S, shell=True, capture_output=True, text=True)
if r.returncode:
    print(r.stderr[:2000])
    raise SystemExit(1)
light = os.path.join(os.path.dirname(fonts[0]), 'selawkl.ttf')
print(subprocess.run(['/root/atlas/a', fonts[0], light], capture_output=True, text=True).stdout)
