"""Makes gallery/list.txt and the small pictures in gallery/small. GitHub runs it when a picture changes."""
import re
import unicodedata
from pathlib import Path
from PIL import Image

folder = Path(__file__).resolve().parent.parent / 'gallery'
small = folder / 'small'
small.mkdir(exist_ok=True)
lines, used = ['# Made by GitHub. Do not edit.'], set()
pictures = sorted((p for p in folder.iterdir() if p.suffix.lower() in ('.jpg', '.jpeg', '.bmp') and p.is_file()), key=lambda p: p.name.lower())
for p in pictures:
    stem = re.sub(r'[^A-Za-z0-9-]+', '_', unicodedata.normalize('NFKD', p.stem).encode('ascii', 'ignore').decode()).strip('_')[:50] or 'picture'
    name, n = stem, 1
    while name.lower() in used or (name != p.stem and any(q != p and q.stem.lower() == name.lower() for q in pictures)):
        n += 1
        name = '%s_%d' % (stem, n)
    try:
        with Image.open(p) as im:
            if im.format not in ('JPEG', 'BMP'):
                raise ValueError('it is %s' % im.format)
            im = im.convert('RGB')
            im.thumbnail((256, 144))
            if p.stat().st_size > 16 << 20:
                raise ValueError('it is bigger than 16 MB')
            out = small / (name + '.jpg')
            im.save(out, 'JPEG', quality=85)
    except Exception as e:
        print('%s is left out: %s' % (p.name, e))
        continue
    used.add(name.lower())
    target = p.with_name(name + p.suffix.lower())
    if target.name != p.name:
        p.rename(target)
    lines.append('%d %d %s' % (target.stat().st_size, out.stat().st_size, target.name))
for p in small.glob('*.jpg'):
    if p.stem.lower() not in used:
        p.unlink()
(folder / 'list.txt').write_bytes(('\n'.join(lines) + '\n').encode())
print('%d pictures' % (len(lines) - 1))
