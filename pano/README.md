# Pano

Pano is a local, single-user page editor. The editable draft lives in browser
storage. A small Python service saves snapshots on disk and starts Zircon to
serve the read-only pages. Neither service listens outside loopback.

From the repository root with a current Node.js LTS, Python 3.10+ and a C toolchain:

```sh
make
cd pano
npm ci
npm start
```

Open http://127.0.0.1:18745/ using that exact host. Click the pencil next to
the title to rename the page or start blank. Drag objects to move them, or
use Tab and the arrow keys. Double-click a text block to edit. The floating
selection bar resizes, rotates, layers, duplicates and deletes objects.

**Yayınla** creates a new URL on port 18746. The editor accepts up to 200
objects and a 6 MB JSON request including encoded images. Browser storage
limits can be lower. Uploaded photos are resized and converted to JPEG.
Keep a copy of the originals. Clearing site data deletes the local draft.
Published files remain in `pano/published/pages` between starts.

To export just one page, run the following in `pano` after publishing.
Replace the quoted URL with the link you copied.

```sh
python3 export.py 'http://127.0.0.1:18746/?p=YOUR_ID' -o my-page
./my-page --port 8000
```

Open http://127.0.0.1:8000/. Export uses the current renderer and Zircon Pack.
It embeds the selected snapshot and bundled template assets. Follow the
[Pack requirements](../README.md#site-tools). Stop the process with Ctrl+C.

Run `python3 test_publish.py` for isolated snapshot tests. This is a local
prototype with one draft, no user accounts, no public hosting and no
authorization layer. Do not expose the editor or publication directory to the internet.

Fraunces and Caveat are bundled under their respective OFL licenses in `site/`.
The example photographs were generated for this project.
