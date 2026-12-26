"""PurePaste icon v3: dark gray, copy symbol."""
from PIL import Image, ImageDraw
S=512
img=Image.new("RGBA",(S,S),(0,0,0,0)); d=ImageDraw.Draw(img)
d.rounded_rectangle([0,0,S-1,S-1],radius=112,fill=(42,44,48,255))
d.rounded_rectangle([180,90,420,330],radius=36,outline=(255,255,255,190),width=40)
d.rounded_rectangle([90,180,330,420],radius=36,fill=(255,255,255,255))
img.save("app.ico",sizes=[(16,16),(24,24),(32,32),(48,48),(64,64),(128,128),(256,256)])
sheet=Image.new("RGB",(760,380),(250,250,251)); x=40
for sz in [256,128,64,32,16]:
    r=img.resize((sz,sz),Image.LANCZOS); sheet.paste(r,(x,50),r); x+=sz+30
sheet.save("PurePaste-图标预览.png"); print("ok")
