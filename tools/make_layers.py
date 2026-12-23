"""Cut the mockup art into depth layers: assets/layers/*.png and plugin/Layers.h.

Outlines are traced by hand (in the pixel coordinates of tools/grid.py crops); a watershed
snaps each one to the nearest drawn edge. Run from the project root.
"""
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

W, H, BAND = 1344, 516, 4

# name: (crop origin x, y, crop scale, outline points in crop pixels). Back to front.
TRACED = {
    "man": (480, 0, 3, [
        (300, 300), (320, 220), (360, 110), (420, 40), (520, 5), (620, 2), (720, 40), (790, 100),
        (840, 180), (858, 290), (868, 345), (845, 385), (830, 420), (862, 432), (868, 500),
        (842, 580), (806, 600), (800, 680), (815, 850), (870, 910), (800, 1000), (760, 1100),
        (270, 1100), (335, 930), (335, 800), (325, 640), (318, 565), (288, 540), (270, 470),
        (274, 400), (298, 375), (322, 385), (322, 335)]),
    "left": (200, 40, 3, [
        (112, 305), (200, 232), (300, 183), (410, 188), (520, 212), (560, 162), (615, 122),
        (705, 105), (780, 140), (835, 70), (908, 45), (915, 100), (895, 195), (855, 240),
        (890, 300), (910, 395), (960, 380), (965, 520), (900, 620), (915, 700), (925, 830),
        (1080, 870), (900, 925), (720, 900), (600, 830), (400, 900), (250, 1010), (60, 1150), (0, 1440), (-150, 1428), (-165, 1350), (-150, 1275),
        (-105, 1230), (-90, 1170), (-126, 1110), (-120, 1035), (-105, 975), (-150, 915), (-120, 840),
        (-84, 750), (-45, 684), (45, 645), (180, 600), (250, 550), (300, 500), (380, 460),
        (470, 420), (470, 362), (380, 385), (270, 380), (180, 350)]),
    "right": (740, 80, 3, [
        (300, 265), (303, 180), (340, 90), (390, 5), (445, -5), (472, 60), (487, 150), (466, 240),
        (500, 258), (560, 290), (600, 268), (700, 208), (800, 178), (880, 170), (960, 198),
        (1055, 250), (1030, 285), (960, 335), (860, 402), (760, 422), (660, 420), (632, 400),
        (642, 450), (690, 488), (750, 520), (792, 570), (802, 640), (835, 662), (782, 722),
        (800, 800), (620, 790), (430, 700), (300, 700), (180, 722), (80, 782), (38, 760),
        (92, 680), (130, 640), (150, 590), (118, 540), (140, 478), (128, 420), (180, 398),
        (240, 368), (298, 300)]),
    "hand": (200, 40, 3, [
        (1000, 376), (1047, 394), (1068, 440), (1065, 492), (1032, 542), (952, 608), (842, 663),
        (760, 708), (690, 752), (625, 822), (560, 842), (470, 872), (390, 922), (300, 978),
        (232, 1032), (150, 1180), (90, 1300), (60, 1440), (0, 1440), (-24, 1380),
        (-24, 1275), (-15, 1200), (-45, 1140), (-54, 1050), (-30, 960), (15, 885), (120, 810), (240, 756), (330, 795), (388, 732), (468, 662), (538, 600), (658, 548),
        (758, 500), (858, 448), (938, 398)]),
    "title": (180, 260, 2, [
        (160, 262), (232, 235), (300, 170), (380, 133), (470, 118), (532, 148), (600, 170),
        (660, 175), (702, 158), (760, 138), (832, 133), (900, 173), (962, 190), (1040, 195),
        (1100, 198), (1150, 138), (1240, 118), (1340, 88), (1420, 78), (1472, 128), (1522, 128),
        (1640, 48), (1702, 18), (1802, 44), (1862, 48), (1952, 28), (2002, 60), (2045, 200),
        (2038, 292), (2002, 345), (1932, 422), (1862, 462), (1802, 462), (1762, 455),
        (1760, 560), (140, 560), (148, 500), (168, 400), (198, 320), (160, 300)]),
}


def polygon(origin_x, origin_y, scale, points):
    mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(mask).polygon([(origin_x + x / scale, origin_y + y / scale) for x, y in points], fill=255)
    return np.array(mask) > 0


def snap(rough, edges):
    """Let the boundary settle on the strongest edge within BAND pixels of the tracing."""
    markers = np.zeros(rough.shape, np.int16)
    markers[ndimage.binary_erosion(rough, iterations=BAND, border_value=1)] = 1
    markers[~ndimage.binary_dilation(rough, iterations=BAND)] = 2
    out = ndimage.watershed_ift(edges, markers) == 1
    out = ndimage.binary_opening(out, iterations=1) | ndimage.binary_erosion(rough, iterations=BAND, border_value=1)
    return ndimage.binary_fill_holes(out)


def nearest_fill(pixels, known):
    index = ndimage.distance_transform_edt(~known, return_distances=False, return_indices=True)
    return pixels[index[0], index[1]]


def main():
    art = np.array(Image.open("assets/mockup.png").convert("RGB"))[:H, :W]
    smooth = ndimage.gaussian_filter(art.astype(float), (0.8, 0.8, 0))
    grad = sum(np.hypot(ndimage.sobel(smooth[..., c], 0), ndimage.sobel(smooth[..., c], 1)) for c in range(3))
    edges = (255 * np.clip(grad / np.percentile(grad, 99), 0, 1)).astype(np.uint8)

    # Each keeps a few pixels of its own glow, so the edge is not shaved.
    masks = {name: ndimage.binary_dilation(snap(polygon(*spec[:3], spec[3]), edges), iterations=4) for name, spec in TRACED.items()}
    out = Path("assets/layers")
    out.mkdir(exist_ok=True)

    # Background: paint the characters out, so moving them never shows a double.
    everything = ndimage.binary_dilation(np.logical_or.reduce(list(masks.values())), iterations=7)
    # The painted KEY and MAX badges go too: the live ones stay put while this plate moves.
    everything[266:408, 8:112] = True
    everything[294:392, 1212:1326] = True
    plate = nearest_fill(art, ~everything).astype(float)
    soft = ndimage.gaussian_filter(plate, (5, 5, 0))
    plate[everything] = soft[everything]
    Image.fromarray(plate.astype(np.uint8)).save(out / "bg.png", optimize=True)

    names = list(masks)
    offsets = {}
    for i, name in enumerate(names):
        front = np.logical_or.reduce([masks[n] for n in names[i + 1:]] + [np.zeros((H, W), bool)])
        visible = masks[name] & ~front
        # Carry the colour a little way under whatever is in front, so no gap opens in motion.
        hidden = front & ndimage.binary_dilation(visible, iterations=14) & ndimage.binary_dilation(masks[name], iterations=2)
        rgb = art.copy()
        rgb[hidden] = nearest_fill(art, visible)[hidden]
        alpha = ndimage.gaussian_filter((visible | hidden).astype(float), 0.7)
        ys, xs = np.nonzero(alpha > 0.01)
        box = (slice(ys.min(), ys.max() + 1), slice(xs.min(), xs.max() + 1))
        rgba = np.dstack([rgb[box], (alpha[box] * 255).astype(np.uint8)])
        rgba[rgba[..., 3] == 0] = 0
        Image.fromarray(rgba, "RGBA").save(out / f"{name}.png", optimize=True)
        offsets[name] = (int(xs.min()), int(ys.min()))
        assert visible.sum() > 3000, f"{name}: outline lost ({visible.sum()} px)"

    lines = "".join(f"inline constexpr int {n}X = {x}, {n}Y = {y};\n" for n, (x, y) in offsets.items())
    Path("plugin/Layers.h").write_text("// Written by tools/make_layers.py.\n#pragma once\n\nnamespace layers {\n" + lines + "}\n")

    # A check picture: each layer tinted over the art.
    tint = art.astype(float)
    for name, colour in zip(names, [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 255, 255)]):
        m = masks[name]
        tint[m] = tint[m] * 0.5 + np.array(colour) * 0.5
    Path("build").mkdir(exist_ok=True)
    Image.fromarray(tint.astype(np.uint8)).save("build/layers_check.png")
    print(offsets)


if __name__ == "__main__":
    main()
