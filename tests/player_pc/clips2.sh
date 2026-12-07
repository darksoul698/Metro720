#!/bin/bash
# Videos for testing places and subtitles: each picture carries its number, each second has a beep and a subtitle
# "cue N" showing for its first half.
set -e
c=/root/playtest/clips
mkdir -p $c
[ -f $c/num.mkv ] && exit 0
python3 - $c <<'END'
import sys
c = sys.argv[1]
def stamp(s):
    return '%02d:%02d:%02d,%03d' % (s // 3600, s // 60 % 60, int(s) % 60, round(s * 1000) % 1000)
entry = lambda n, words: '%d\n%s --> %s\n%s\n' % (n + 1, stamp(n), stamp(n + 0.5), words)
open(c + '/cues.srt', 'w').write('\n'.join(entry(n, '<i>cue %d</i>' % n) for n in range(60)))
# beside ext.mkv: UTF-8 with a mark and CRLF, UTF-16, and the Windows Cyrillic and Latin sets
body = lambda extra: '\n'.join(entry(n, 'cue %d %s' % (n, extra)) for n in range(60))
open(c + '/ext.srt', 'wb').write(b'\xef\xbb\xbf' + body('plain é').replace('\n', '\r\n').encode('utf-8'))
open(c + '/ext.uk.srt', 'wb').write(body('Привіт').encode('utf-16'))
open(c + '/ext.ru.srt', 'wb').write(body('Привет, мир').encode('cp1251'))
open(c + '/ext.fr.srt', 'wb').write(body('déjà vu, ça œuvre').encode('cp1252'))
END
f="ffmpeg -v error -nostdin -y"
picture="color=c=black:s=320x180:r=25:d=60,format=gray,geq=lum='if(lt(Y,20),if(mod(floor(N/pow(2,floor(X/20))),2),235,16),16)',format=yuv420p"
beep="aevalsrc='if(lt(mod(t,1),0.04),0.8*sin(2*PI*1000*t),0)':d=60"
x="-c:v libx264 -preset veryfast -pix_fmt yuv420p -bf 3"
$f -f lavfi -i "$picture" -f lavfi -i "$beep:s=44100" -f lavfi -i "$beep:s=48000" -i $c/cues.srt -i $c/cues.srt \
	-map 0 -map 1 -map 2 -map 3 -map 4 $x -g 50 -c:a:0 aac -ac:a:0 2 -c:a:1 ac3 -ac:a:1 6 -c:s:0 subrip -c:s:1 ass \
	-metadata:s:a:0 language=ukr -metadata:s:a:1 language=eng -metadata:s:s:0 language=eng -metadata:s:s:1 language=rus \
	-metadata:s:s:1 title="Styled" $c/num.mkv
# key pictures 10 s apart, none for scene changes
$f -i $c/num.mkv -map 0:v -map 0:a:1 -map 0:s:0 -c:a copy -c:s copy $x -g 250 -keyint_min 250 -sc_threshold 0 $c/numlong.mkv
$f -i $c/num.mkv -map 0:v -map 0:a:0 -map 0:s:0 -c:v copy -c:a copy -c:s mov_text -metadata:s:s:0 language=eng $c/num.mp4
$f -i $c/num.mkv -map 0:v -map 0:a:1 -c copy $c/num.ts
$f -i $c/num.mkv -map 0:v -map 0:a:1 -map 0:s:0 -c copy $c/ext.mkv
$f -i $c/num.mkv -map 0:v -c copy $c/nums.mkv
ls -l $c/num* $c/ext*
