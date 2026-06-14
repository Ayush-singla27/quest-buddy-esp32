from PIL import Image, ImageSequence
import struct
import io

INPUT_GIF = "hornet-loop.gif"
OUTPUT_MJPEG = "video-loop.mjpg"

MAX_W = 90
MAX_H = 120
JPEG_QUALITY = 35

gif = Image.open(INPUT_GIF)

with open(OUTPUT_MJPEG, "wb") as out:

    frame_count = 0

    for frame in ImageSequence.Iterator(gif):

        frame = frame.convert("RGB")

        # frame.thumbnail((MAX_W, MAX_H), Image.NEAREST)
        frame = frame.resize((MAX_W, MAX_H), Image.NEAREST)


        # Encode frame to JPEG in memory
        buf = io.BytesIO()

        frame.save(
            buf,
            format="JPEG",
            quality=JPEG_QUALITY,
            optimize=True
        )

        jpg = buf.getvalue()

        # Write frame size first (4 bytes)
        out.write(struct.pack(">I", len(jpg)))

        # Write JPEG frame
        out.write(jpg)

        print(f"Frame {frame_count}: {len(jpg)} bytes")

        frame_count += 1

print("Done")


# from PIL import Image, ImageSequence
# import struct
# import io

# INPUT_GIF = "noSleepGif.gif"
# OUTPUT_MJPEG = "video.mjpg"

# WIDTH = 320
# HEIGHT = 240

# JPEG_QUALITY = 35

# gif = Image.open(INPUT_GIF)

# with open(OUTPUT_MJPEG, "wb") as out:

#     frame_count = 0

#     for frame in ImageSequence.Iterator(gif):

#         frame = frame.convert("RGB")

#         # FORCE resize
#         frame = frame.resize(
#             (WIDTH, HEIGHT),
#             Image.NEAREST
#         )

#         buf = io.BytesIO()

#         frame.save(
#             buf,
#             format="JPEG",
#             quality=JPEG_QUALITY,
#             optimize=True
#         )

#         jpg = buf.getvalue()

#         out.write(struct.pack(">I", len(jpg)))
#         out.write(jpg)

#         print(
#             f"Frame {frame_count}: "
#             f"{len(jpg)} bytes"
#         )

#         frame_count += 1

# print("Done")