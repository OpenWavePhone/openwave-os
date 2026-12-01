from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread
import time
from urllib.parse import urlsplit, parse_qs

PAYLOAD = b'OpenWave browser download fixture 38\n' * 1024
APK = bytes(range(256)) * (32 * 1024)
RPM = b'\xed\xab\xee\xdb' + b'OpenWave rpm fixture\n' * 8192


class BrowserFixture:
    def __init__(self):
        self.reports = []
        fixture = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                print('BROWSER_HTTP', self.command, urlsplit(self.path).path, flush=True)

            def do_GET(self):
                path = urlsplit(self.path)
                status, kind, body = 200, 'text/html; charset=utf-8', b''
                if path.path == '/dl':
                    fixture.reports.append({'path': ['/dl'], 'user_agent': [self.headers.get('User-Agent', '')]})
                    body = b'''<!doctype html><title>Download QA</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<a id="blank" href="/popup-target" target="_blank" style="display:block;height:260px;background:#e8f0fe;font:28px sans-serif;padding:20px">Open in new tab</a>
<h1>Download QA</h1><p><a id="apk" href="/F-Droid.apk">Download F-Droid</a></p>
<p><a id="rpm" href="/files/openwave-test-1.0.rpm">openwave-test-1.0.rpm</a></p>'''
                elif path.path == '/autopopup':
                    body = b'''<!doctype html><title>Auto popup</title><h1>Auto popup</h1>
<script>setTimeout(function () { window.open('/script-popup'); }, 500);</script>'''
                elif path.path in ('/popup-target', '/script-popup'):
                    fixture.reports.append({'path': [path.path]})
                    body = b'<!doctype html><title>Popup target</title><h1>Opened in a new tab</h1>'
                elif path.path == '/F-Droid.apk':
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/vnd.android.package-archive')
                    self.send_header('Content-Length', str(len(APK)))
                    self.send_header('Cache-Control', 'no-store')
                    self.end_headers()
                    for offset in range(0, len(APK), 128 * 1024):
                        self.wfile.write(APK[offset:offset + 128 * 1024])
                        self.wfile.flush()
                        time.sleep(0.15)
                    return
                elif path.path == '/files/openwave-test-1.0.rpm':
                    kind, body = 'application/x-rpm', RPM
                elif path.path == '/page':
                    body = b'''<!doctype html><title>OpenWave Browser Actions QA</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<h1>OpenWave Browser Actions QA</h1><a href="/attachment">Download fixture</a>
<script>fetch('/report?stored='+encodeURIComponent(localStorage.getItem('ow-actions-qa')));
localStorage.setItem('ow-actions-qa','stored');</script>'''
                elif path.path == '/mobile':
                    body = b'''<!doctype html><title>Mobile layout check</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>body{margin:0;font:20px sans-serif;background:#fff;color:#111}
header{background:#1a73e8;color:#fff;padding:18px 16px;font-size:26px}
main{padding:16px}p{line-height:1.4}.row{display:flex;gap:10px}
.row div{flex:1;background:#e8f0fe;padding:12px;border-radius:8px}
#info{font:bold 22px monospace;background:#fff3cd;padding:10px;border-radius:8px;word-break:break-all}
@media (max-width:600px){header:after{content:" - narrow layout"}}</style>
<header>Mobile layout check</header><main>
<p id="info">measuring</p>
<div class="row"><div>One</div><div>Two</div></div>
<p>Search on page: the word mobile appears here and mobile there, so the find bar has matches to count.</p>
<script>document.getElementById('info').textContent='innerWidth='+innerWidth+' dpr='+devicePixelRatio.toFixed(2)
+' narrow='+matchMedia('(max-width:600px)').matches+' mobileUA='+/Mobile/.test(navigator.userAgent);</script>
</main>'''
                elif path.path == '/attachment':
                    kind, body = 'application/octet-stream', PAYLOAD
                elif path.path == '/report':
                    fixture.reports.append(parse_qs(path.query))
                    kind, body = 'text/plain', b'ok'
                else:
                    status, kind, body = 404, 'text/plain', b'not found'
                self.send_response(status)
                self.send_header('Content-Type', kind)
                self.send_header('Content-Length', str(len(body)))
                self.send_header('Cache-Control', 'no-store')
                if path.path == '/attachment':
                    self.send_header('Content-Disposition', 'attachment; filename="ow-browser-actions-qa.bin"')
                self.end_headers()
                self.wfile.write(body)

        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.thread = Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    @property
    def url(self):
        return f'http://10.0.2.2:{self.server.server_port}/page'

    def close(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
