"""Test server for the in-viewer room renderer (compare.html): serves this folder, the extracted disc's files/
under /disc/, build/maps/scripts.json, and Blender reference renders under /ref/.

    py -3 tools/maprender/web/serve_test.py [reference folder] [port] [fresh references folder] [output folder]

Local only (127.0.0.1). Writes only PNGs, only under the output folder (default build/maps_web, gitignored).
"""
import http.server
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..', '..'))
REF = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, 'build', 'maps', 'raw')
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8790
ROOTS = {'/disc/': os.path.join(REPO, 'disc', 'DATA', 'files'), '/ref/': REF,
         '/rooms/': os.path.join(REPO, 'build', 'maps', 'rooms'),
         # fresh Blender references made for a few rooms (their raw files, and rooms/ under them): compare.html?alt
         '/alt/': sys.argv[3] if len(sys.argv) > 3 else os.path.join(REPO, 'build', 'maps', 'raw'),
         # the Blender build's icons (icons.html compares against them) and the project's own icons
         '/icons_ref/': os.path.join(REPO, 'build', 'maps', 'icons'), '/own/': os.path.join(REPO, 'assets', 'icons'),
         # the Blender build's overviews and how they're drawn (overview.html)
         '/ov_ref/': os.path.join(REPO, 'build', 'maps', 'overview'),
         '/overview_draw.json': os.path.join(REPO, 'build', 'maps', 'overview', 'draw.json'),
         '/scripts.json': os.path.join(REPO, 'build', 'maps', 'scripts.json')}
# where render_all.html saves (POST /save/<path>, PNGs only) and what /out/ serves: the viewer run from it
OUT = sys.argv[4] if len(sys.argv) > 4 else os.path.join(REPO, 'build', 'maps_web')
ROOTS['/out/'] = OUT


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=HERE, **kwargs)

    def translate_path(self, path):
        path = path.split('?')[0]
        for prefix, root in ROOTS.items():
            if path.startswith(prefix):
                rest = os.path.normpath(path[len(prefix):].lstrip('/')) if prefix.endswith('/') else ''
                if rest.startswith('..'):
                    return os.path.join(HERE, '__nothing__')
                return os.path.join(root, rest) if rest else root
        return super().translate_path(path)

    def do_POST(self):
        path = self.path.split('?')[0]
        rest = os.path.normpath(path[len('/save/'):].lstrip('/')) if path.startswith('/save/') else ''
        if not rest or rest.startswith('..') or os.path.isabs(rest) or not rest.endswith('.png'):
            self.send_error(403)
            return
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        dest = os.path.join(OUT, rest)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, 'wb') as f:
            f.write(body)
        self.send_response(204)
        self.end_headers()

    def end_headers(self):
        self.send_header('Cache-Control', 'no-cache')
        super().end_headers()

    def log_message(self, *args):
        pass


Handler.extensions_map['.js'] = 'text/javascript'
print(f'http://127.0.0.1:{PORT}/compare.html', flush=True)
http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
