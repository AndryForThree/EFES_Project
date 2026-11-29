"""Convert polygon SVGs or transparent PNGs to filled KiCad artwork.

No logo geometry is stored here. SVG curves are flattened before polygonization;
unsupported SVG constructs are rejected rather than silently misinterpreted.
"""
import re
from pathlib import Path
from xml.etree import ElementTree as ET

from PIL import Image, ImageDraw, ImageFont
from shapely import constrained_delaunay_triangles, make_valid
from shapely.affinity import scale, translate
from shapely.geometry import GeometryCollection, LineString, Polygon, box
from shapely.ops import unary_union, polygonize


def polygon_parts(geometry):
    if geometry.geom_type == 'Polygon':
        yield geometry
    elif hasattr(geometry, 'geoms'):
        for part in geometry.geoms:
            yield from polygon_parts(part)


def read_svg(path):
    root = ET.parse(path).getroot()
    # Preserve the exact polygon interpretation used for the supplied SBW SVG.
    if any(e.tag.split('}')[-1] not in ('svg', 'title', 'desc', 'path') or
           (e.tag.endswith('path') and (e.get('fill-rule') != 'evenodd' or
            set(re.findall('[A-Za-z]', e.get('d', ''))) - {'M', 'L', 'Z'})) for e in root.iter()):
        return read_vector_svg(root)
    pieces = []
    for item in root.iter():
        kind = item.tag.split('}')[-1]
        if kind not in ('svg', 'title', 'desc', 'path') or 'transform' in item.attrib:
            raise ValueError('KiCad input must contain untransformed polygon paths (M/L/Z)')
        if kind != 'path':
            continue
        if item.get('fill-rule') != 'evenodd' or item.get('stroke') not in (None, 'none'):
            raise ValueError('KiCad input requires filled evenodd paths without strokes')
        tokens = re.findall(r'[A-Za-z]|[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?', item.attrib['d'])
        filled, points, command = GeometryCollection(), [], None
        index = 0
        while index < len(tokens):
            token = tokens[index]
            if token in ('M', 'L'):
                if token == 'M' and points:
                    raise ValueError('Close every SVG contour with Z')
                command = token
                index += 1
            elif token == 'Z':
                if len(points) < 3:
                    raise ValueError('SVG contour needs at least three vertices')
                filled = filled.symmetric_difference(make_valid(Polygon(points)))
                points, command = [], None
                index += 1
            elif re.fullmatch(r'[A-Za-z]', token) or command is None:
                raise ValueError(f'Unsupported SVG path command: {token}; export absolute M/L/Z polygons')
            else:
                points.append((float(tokens[index]), float(tokens[index+1])))
                index += 2
        if points:
            raise ValueError('Unclosed SVG contour')
        pieces.append(filled)
    geometry = unary_union(pieces)
    if geometry.is_empty:
        raise ValueError('SVG contains no filled polygons')
    return geometry


def read_vector_svg(root, tolerance=0.02):
    """Filled SVG paths/polygons with nonzero/evenodd winding and fine curves.

    Tolerance is measured in SVG user units, never in raster pixels. Transforms,
    strokes and transparency are deliberately rejected by this filled-art reader.
    """
    from fontTools.pens.basePen import BasePen
    from fontTools.svgLib.path import parse_path

    class OutlinePen(BasePen):
        def __init__(self):
            super().__init__(None)
            self.rings, self.points = [], []

        def _moveTo(self, point):
            if self.points:
                self._closePath()
            self.points = [point]

        def _lineTo(self, point):
            self.points.append(point)

        def _curveToOne(self, p1, p2, p3):
            def distance_sq(point, start, end):
                dx, dy = end[0]-start[0], end[1]-start[1]
                t = max(0, min(1, ((point[0]-start[0])*dx+(point[1]-start[1])*dy)/(dx*dx+dy*dy))) if dx or dy else 0
                return (point[0]-start[0]-t*dx)**2 + (point[1]-start[1]-t*dy)**2

            def midpoint(a, b):
                return ((a[0]+b[0])/2, (a[1]+b[1])/2)

            def flatten(p0, p1, p2, p3, depth=0):
                if max(distance_sq(p1, p0, p3), distance_sq(p2, p0, p3)) <= tolerance*tolerance:
                    self.points.append(p3)
                    return
                if depth >= 24:
                    raise ValueError('SVG curve cannot be flattened to the requested tolerance')
                a, b, c = midpoint(p0, p1), midpoint(p1, p2), midpoint(p2, p3)
                d, e = midpoint(a, b), midpoint(b, c)
                middle = midpoint(d, e)
                flatten(p0, a, d, middle, depth+1)
                flatten(middle, e, c, p3, depth+1)

            flatten(self.points[-1], p1, p2, p3)

        def _qCurveToOne(self, control, end):
            start = self.points[-1]
            self._curveToOne(tuple(start[i]+2*(control[i]-start[i])/3 for i in (0, 1)),
                             tuple(end[i]+2*(control[i]-end[i])/3 for i in (0, 1)), end)

        def _closePath(self):
            if len(self.points) >= 3:
                self.rings.append(self.points)
            self.points = []

        _endPath = _closePath  # SVG fills implicitly close open contours.

    classes = {}
    for element in root.iter():
        if element.tag.split('}')[-1] == 'style':
            for selector, declarations in re.findall(r'([^{}]+)\{([^{}]*)\}', element.text or ''):
                if not re.fullmatch(r'\s*\.[\w-]+\s*', selector):
                    raise ValueError('Only simple SVG class selectors are supported')
                classes[selector.strip()[1:]] = dict(re.findall(r'([\w-]+)\s*:\s*([^;]+)', declarations))

    def winding(ring, point):
        count = 0
        for a, b in zip(ring, ring[1:]+ring[:1]):
            cross = (b[0]-a[0])*(point.y-a[1])-(point.x-a[0])*(b[1]-a[1])
            if a[1] <= point.y < b[1] and cross > 0:
                count += 1
            elif b[1] <= point.y < a[1] and cross < 0:
                count -= 1
        return count

    pieces = []

    def visit(element, inherited):
        kind = element.tag.split('}')[-1]
        if kind in ('defs', 'style', 'title', 'desc'):
            return
        if kind not in ('svg', 'g', 'path', 'polygon') or 'transform' in element.attrib:
            raise ValueError('KiCad SVG supports untransformed filled paths/polygons')
        style = dict(inherited)
        for cls in element.get('class', '').split():
            style.update(classes[cls])
        style.update(dict(re.findall(r'([\w-]+)\s*:\s*([^;]+)', element.get('style', ''))))
        style.update({k: v for k, v in element.attrib.items() if k in ('fill', 'fill-rule', 'stroke', 'opacity', 'fill-opacity')})
        if style.get('stroke', 'none') != 'none' or any(float(style.get(k, 1)) != 1 for k in ('opacity', 'fill-opacity')):
            raise ValueError('KiCad SVG input must have opaque fills and no strokes')
        if kind in ('svg', 'g'):
            for child in element:
                visit(child, style)
            return
        if style.get('fill', 'black') == 'none':
            return
        if kind == 'path':
            pen = OutlinePen()
            parse_path(element.attrib['d'], pen)
            if pen.points:
                pen._closePath()
            rings = pen.rings
        else:
            numbers = [float(n) for n in re.findall(r'[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?', element.attrib['points'])]
            rings = [list(zip(numbers[::2], numbers[1::2]))]
        boundaries = unary_union([LineString(ring + ring[:1]) for ring in rings])
        for face in polygonize(boundaries):
            point = face.representative_point()
            number = sum(winding(ring, point) for ring in rings)
            filled = number % 2 != 0 if style.get('fill-rule', 'nonzero') == 'evenodd' else number != 0
            if filled:
                pieces.append(face)

    visit(root, {})
    result = unary_union(pieces)
    if result.is_empty:
        raise ValueError('SVG contains no visible filled paths')
    return result


def read_png(path):
    """Trace the alpha silhouette as pixel-cell polygons, preserving all holes."""
    with Image.open(path) as image:
        alpha = image.convert('RGBA').getchannel('A')
    if alpha.getextrema()[0] == 255:
        raise ValueError(f'KiCad PNG needs a transparent background: {path}')
    mask = alpha.point(lambda a: 255 if a >= 128 else 0)
    rectangles = []
    pixels = mask.load()
    for y in range(mask.height):
        start = None
        for x in range(mask.width + 1):
            filled = x < mask.width and pixels[x, y] != 0
            if filled and start is None:
                start = x
            elif not filled and start is not None:
                rectangles.append(box(start, y, x, y + 1))
                start = None
    geometry = unary_union(rectangles).simplify(0.35, preserve_topology=True)
    if geometry.is_empty:
        raise ValueError(f'KiCad PNG has no visible silhouette: {path}')
    return geometry


def artwork(geometry, width_mm):
    x0, y0, x1, y1 = geometry.bounds
    factor = width_mm / (x1 - x0)
    return scale(translate(geometry, -(x0+x1)/2, -(y0+y1)/2), factor, factor, origin=(0, 0))


def footprint(name, geometry, source='source/SBW/pcb.svg'):
    lines = [f'(footprint "{name}"', '  (version 20240108)', '  (generator "graphic_assets")',
             '  (layer "F.Cu")', f'  (descr "Generated from {source}; do not edit")',
             '  (attr board_only exclude_from_pos_files exclude_from_bom)',
             '  (property "Reference" "REF**" (at 0 0) (layer "F.Fab")',
             '    (effects (font (size 1 1) (thickness 0.15)) (hide yes)))',
             f'  (property "Value" "{name}" (at 0 0) (layer "F.Fab")',
             '    (effects (font (size 1 1) (thickness 0.15)) (hide yes)))']
    for polygon in polygon_parts(geometry):
        # KiCad fp_poly has no holes: triangulate only polygons needing them.
        regions = constrained_delaunay_triangles(polygon).geoms if polygon.interiors else [polygon]
        for region in regions:
            points = ' '.join(f'(xy {x:.5f} {y:.5f})' for x, y in list(region.exterior.coords)[:-1])
            lines.append(f'  (fp_poly (pts {points}) (stroke (width 0) (type solid)) (fill yes) (layer "F.SilkS"))')
    return '\n'.join(lines + [')', ''])


def generate_kicad(config, base_dir):
    sources = {}
    output = base_dir / config['output_dir']
    output.mkdir(parents=True, exist_ok=True)
    rendered, expected = [], set()
    for variant in config['variants']:
        source_name = variant.get('source', config.get('source'))
        path = base_dir / source_name
        if source_name not in sources:
            if path.suffix.lower() == '.png':
                sources[source_name] = read_png(path)
            elif path.suffix.lower() == '.svg':
                sources[source_name] = read_svg(path)
            else:
                raise ValueError(f'Unsupported KiCad source: {path}')
        source = sources[source_name]
        geometry = source.intersection(box(*variant['crop'])) if 'crop' in variant else source
        if geometry.is_empty:
            raise ValueError('Empty KiCad crop')
        for width in variant['widths_mm']:
            if not 3 <= width <= 100:
                raise ValueError('KiCad widths must be within 3..100 mm')
            name = f'{variant["name"]}_{width:g}mm'.replace('.', 'p')
            if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_]+', name) or name in expected:
                raise ValueError(f'Invalid or duplicate footprint name: {name}')
            expected.add(name)
            scaled = artwork(geometry, width)
            (output / f'{name}.kicad_mod').write_text(footprint(name, scaled, source_name))
            rendered.append((name, scaled))
    # Shared project library: only manage this generator's logo/size series.
    for path in output.glob('*.kicad_mod'):
        if re.fullmatch(r'(?:SBW|PoliTO)_(?:Logo|Symbol)_\d+(?:p\d+)?mm', path.stem) and path.stem not in expected:
            path.unlink()
    preview = base_dir / config['preview']
    preview.parent.mkdir(parents=True, exist_ok=True)
    columns = 3
    supersample = 3
    size = (columns * 520, ((len(rendered)+columns-1)//columns) * 450)
    sheet = Image.new('RGB', (size[0]*supersample, size[1]*supersample), '#143f32')
    draw = ImageDraw.Draw(sheet)
    try:
        label_font = ImageFont.truetype('DejaVuSans.ttf', 12*supersample)
    except OSError:
        label_font = ImageFont.load_default()
    for i, (name, geometry) in enumerate(rendered):
        cx, cy = (i % columns)*520 + 260, (i // columns)*450 + 240
        draw.text(((cx-230)*supersample, (cy-210)*supersample), name, fill='white', font=label_font)
        for polygon in polygon_parts(geometry):
            coords = lambda ring: [((cx+x*12)*supersample, (cy+y*12)*supersample) for x, y in ring.coords]
            draw.polygon(coords(polygon.exterior), fill='white')
            for ring in polygon.interiors:
                draw.polygon(coords(ring), fill='#143f32')
    sheet.resize(size, Image.Resampling.LANCZOS).save(preview)
    print(f'Generated {len(expected)} KiCad footprints: {output}')
