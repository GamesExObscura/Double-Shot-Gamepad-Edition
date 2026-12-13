# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the approved splash from its PNG; requires FFmpeg and splash-encode."""
import pathlib,subprocess,struct,argparse
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ffmpeg',default='ffmpeg');p.add_argument('--encoder',type=pathlib.Path,required=True);a=p.parse_args()
root=pathlib.Path(__file__).resolve().parents[1];media=root/'firmware/media';work=root/'build/splash';work.mkdir(parents=True,exist_ok=True)
png=root/'tools/splash/DoubleShot-Gamepad-Edition-preview.png';raw=work/'splash.i420';idr=work/'splash-idr.drc'
subprocess.run([a.ffmpeg,'-v','error','-threads','1','-y','-i',str(png),'-vf','pad=864:480:0:0:black','-pix_fmt','yuv420p','-f','rawvideo',str(raw)],check=True)
subprocess.run([str(a.encoder.resolve()),str(raw),str(idr)],check=True)
picture=idr.read_bytes();hold=(media/'hold-p.drc').read_bytes();header=bytearray((media/'standby-idr-p.drc').read_bytes()[:32])
assert len(header)==32 and struct.unpack_from('<III',header,16)==(864,480,60)
struct.pack_into('<I',header,28,2)
(media/'standby-idr-p.drc').write_bytes(header+picture+hold)
print('Splash regenerated. Rebuild firmware to include it; nothing was flashed.')
