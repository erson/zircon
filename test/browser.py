"""Optional real browser checks. Install Playwright and its Chromium binary first."""
import gzip
import os
import subprocess
import tempfile
from pathlib import Path
from playwright.sync_api import sync_playwright, expect

with tempfile.TemporaryDirectory() as folder, sync_playwright() as pw:
    root = Path(folder)
    html = root/'index.html'
    css = root/'site.css'
    html.write_text('<!doctype html><link rel="stylesheet" href="/site.css"><input><p>first</p>' + '<br>'*120)
    css.write_text('p{color:red}')
    gz = root/'site.css.gz'
    gz.write_bytes(gzip.compress(css.read_bytes()))
    epoch = 1700000000000000000
    os.utime(css, ns=(epoch,epoch))
    os.utime(gz, ns=(epoch,epoch))
    browser = pw.chromium.launch()
    page = browser.new_page()
    errors = []
    responses = []
    page.on("response", lambda r: responses.append((r.url, r.status)))
    page.on('pageerror', lambda error: errors.append(str(error)))
    def start(port):
        proc = subprocess.Popen(['bin/zircon', root, '--live', '--port', port],
                                stdout=subprocess.PIPE, text=True)
        url = proc.stdout.readline().split()[1]
        return proc, url
    server, url = start('auto')
    try:
        page.goto(url)
        page.fill('input', 'retained')
        page.evaluate("""() => {
          window.scrollTo(0, 250); window.saved=42; window.colors = new Set();
          function frame(){colors.add(getComputedStyle(document.querySelector('p')).color);requestAnimationFrame(frame)}
          frame()
        }""")
        tmp = root/'.save'
        tmp.write_text('p{color:blue}')
        os.utime(tmp, ns=(epoch+100000000,epoch+100000000))
        tmp.replace(css)
        expect(page.locator("p")).to_have_css("color", "rgb(0, 0, 255)")
        assert page.evaluate('scrollY===250 && saved===42 && document.activeElement.value==="retained"')
        assert set(page.evaluate('[...colors]')) <= {'rgb(255, 0, 0)', 'rgb(0, 0, 255)'}
        assert any('site.css?__zircon=' in path and status == 200 for path, status in responses)
        css.unlink()
        page.wait_for_timeout(1300)
        assert page.evaluate("getComputedStyle(document.querySelector('p')).color==='rgb(0, 0, 255)'")
        css.write_text('p{color:red}')
        html.write_text(html.read_text().replace('first','second'))
        page.get_by_text('second').wait_for(timeout=6000)
        for action in ['create', 'rename', 'delete']:
            with page.expect_event('load', timeout=6000):
                if action == 'create': (root/'a.txt').touch()
                elif action == 'rename': (root/'a.txt').rename(root/'b.txt')
                else: (root/'b.txt').unlink()
        server.terminate()
        server.wait(timeout=4)
        with page.expect_event('load', timeout=6000):
            server, _ = start(url.rsplit(':',1)[1])
        assert not errors, errors

        landing = browser.new_page(reduced_motion="reduce")
        landing.goto(Path('docs/site/index.html').resolve().as_uri())
        gem = landing.locator('.mineral')
        expect(gem).to_have_css('animation-play-state', 'paused')
        landing.get_by_role('button', name='Rotate crystal').press('Enter')
        expect(gem).to_have_css('animation-play-state', 'running')
        landing.get_by_role('button', name='Pause crystal').press('Space')
        expect(gem).to_have_css('animation-play-state', 'paused')
        for width in (320, 390, 920, 1440):
            landing.set_viewport_size(dict(width=width, height=850))
            assert landing.evaluate('document.documentElement.scrollWidth <= innerWidth')
    finally:
        browser.close()
        server.terminate()
        server.wait(timeout=5)
