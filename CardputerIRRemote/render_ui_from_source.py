from PIL import Image, ImageDraw, ImageFont
from pathlib import Path

# Pixel-accurate canvas size and drawing coordinates follow src/main.cpp:
# drawHeader(), drawPowerScanner(), drawFooter() for the 240x135 Cardputer ADV.
W, H = 240, 135
BLACK=(0,0,0); GREEN=(0,255,0); DARKGREEN=(0,96,0); CYAN=(0,255,255)
LIGHTGREY=(192,192,192); DARKGREY=(80,80,80); WHITE=(255,255,255); YELLOW=(255,255,0)
img=Image.new('RGB',(W,H),BLACK)
d=ImageDraw.Draw(img)
font_path='/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf'
font=ImageFont.truetype(font_path,8)

def text(s,x,y,c):
    d.text((x,y),s,font=font,fill=c,spacing=0)
def right(s,x,y,c):
    box=d.textbbox((0,0),s,font=font)
    text(s,x-(box[2]-box[0]),y,c)
# drawHeader("POWER SCANNER", "TVs")
text('IR POCKET REMOTE',4,2,GREEN)
right('ADV',236,2,DARKGREY)
d.line((4,15,235,15),fill=DARKGREEN,width=1)
text('POWER SCANNER',4,20,CYAN)
text('TVs',4,33,LIGHTGREY)
# drawPowerScanner() body with representative database record
text('TX Grove Yellow GPIO2 RX1 0',4,43,LIGHTGREY)
text('CODE 018 / 246',4,58,CYAN)
d.rectangle((4,72,227,78),outline=DARKGREY,width=1)
d.rectangle((4,72,19,78),fill=GREEN)
text('Samsung / UE55',4,84,WHITE)
text('NEC  0xE0E0',4,98,YELLOW)
text('Did it respond? ENTER=YES  .=NEXT',4,109,LIGHTGREY)
# drawFooter(", PREV   . NEXT / SEND", "DEL EXIT")
d.line((4,119,235,119),fill=DARKGREEN,width=1)
text(', PREV   . NEXT / SEND',4,123,DARKGREY)
right('DEL EXIT',236,123,DARKGREY)
# Save native resolution and a nearest-neighbour enlarged inspection image.
out=Path('/mnt/data/CardputerIRRemote-UI-from-source-240x135.png')
img.save(out)
img.resize((960,540),Image.Resampling.NEAREST).save('/mnt/data/CardputerIRRemote-UI-from-source-preview.png')
print(out, img.size)
