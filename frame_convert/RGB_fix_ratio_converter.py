from PIL import Image, ImageSequence
import struct
import os

MAX_W = 160
MAX_H = 120

gif = Image.open("noSleepGif.gif")

os.makedirs("frames", exist_ok=True)

for i, frame in enumerate(ImageSequence.Iterator(gif)):

    frame = frame.convert("RGB")

    # Resize while preserving aspect ratio
    frame.thumbnail((MAX_W, MAX_H), Image.LANCZOS)

    w, h = frame.size

    with open(f"frames/frame_{i:03d}.rgb565", "wb") as f:

        # Write width + height first
        f.write(struct.pack(">HH", w, h))

        for py in range(h):
            for px in range(w):

                r, g, b = frame.getpixel((px, py))

                rgb565 = (
                    ((r & 0xF8) << 8) |
                    ((g & 0xFC) << 3) |
                    (b >> 3)
                )

                f.write(struct.pack(">H", rgb565))

print("Done")