import argparse
import subprocess
from pathlib import Path


def pixels(source, frame, crop=None):
    command = ["magick", str(source), "-coalesce", "-clone", str(frame), "-delete", "0--2"]
    if crop:
        command.extend(["-crop", crop, "+repage"])
    command.extend(["-blur", "0x0.4", "-depth", "8", "rgb:-"])
    rgb = subprocess.check_output(command)
    width = 164 if crop else 466
    offset_x, offset_y = (148, 160) if crop else (0, 0)
    threshold = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
    output = bytearray()
    for index in range(0, len(rgb), 3):
        pixel = index // 3
        level = threshold[(pixel // width + offset_y) % 4][(pixel % width + offset_x) % 4]
        red, green, blue = rgb[index:index + 3]
        channels = [(value * maximum * 16 + level * 255) // (255 * 16)
                    for value, maximum in ((red, 31), (green, 63), (blue, 31))]
        output.extend(((channels[0] << 11) | (channels[1] << 5) | channels[2]).to_bytes(2, 'little'))
    return output


parser = argparse.ArgumentParser()
parser.add_argument('source', type=Path)
parser.add_argument('output', type=Path)
args = parser.parse_args()
portrait = pixels(args.source, 0)
for frame in (0, 50, 51, 53, 54):
    portrait.extend(pixels(args.source, frame, '164x92+148+160'))
assert len(portrait) == 466 * 466 * 2 + 5 * 164 * 92 * 2
args.output.write_bytes(portrait)
