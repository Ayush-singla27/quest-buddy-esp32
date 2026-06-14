from PIL import Image
import os

gif = Image.open("cat.gif")

os.makedirs("frames", exist_ok=True)

frame = 0

while True:
    try:
        gif.seek(frame)

        img = gif.convert("RGB")

        width, height = img.size

        with open(f"frames/frame_{frame:03d}.rgb565", "wb") as f:
            for y in range(height):
                for x in range(width):
                    r, g, b = img.getpixel((x, y))

                    rgb565 = (
                        ((r & 0xF8) << 8) |
                        ((g & 0xFC) << 3) |
                        (b >> 3)
                    )

                    f.write(rgb565.to_bytes(2, "big"))

        print("Saved frame", frame)

        frame += 1

    except EOFError:
        break