"""Abstract icon (no text): two overlapping rounded squares on a
blue-to-teal gradient, evoking 'copy'. Outputs app.ico (multi-size)."""
from PIL import Image, ImageDraw

S = 512
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
px = img.load()
top = (37, 99, 235)     # blue
bottom = (13, 148, 136)  # teal
for y in range(S):
    t = y / (S - 1)
    r = int(top[0] + (bottom[0] - top[0]) * t)
    g = int(top[1] + (bottom[1] - top[1]) * t)
    b = int(top[2] + (bottom[2] - top[2]) * t)
    for x in range(S):
        px[x, y] = (r, g, b, 255)

# rounded-corner mask
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=110, fill=255)
img.putalpha(mask)

d = ImageDraw.Draw(img)
# back square (translucent white outline)
d.rounded_rectangle([150, 110, 402, 362], radius=42, outline=(255, 255, 255, 170), width=30)
# front square (solid white outline, offset down-left)
d.rounded_rectangle([110, 150, 362, 402], radius=42, outline=(255, 255, 255, 255), width=34)
# small dot accent
d.ellipse([368, 368, 424, 424], fill=(255, 255, 255, 255))

img.save("app.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
img.resize((256, 256), Image.LANCZOS).save("icon_preview.png")
print("icon written")
