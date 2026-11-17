"""真实登录页 smoke：临时注入一次 Enter，让 pure-admin 登录页走 axios/XHR 到本地 mock。

用法（在项目根）：
    python tests\\login_smoke.py
可选参数：dist/index.html 路径、输出 PNG 路径。
"""
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIST = os.path.join(ROOT, "tests", "corpus", "pure-admin-thin", "dist", "index.html")
EXE = os.path.join(ROOT, "build", "webglance.exe")
SERVER = os.path.join(ROOT, "tests", "xhr_server.py")
PORT = "8123"
OUT = os.path.join(ROOT, "build", "_s29_login.png")

ENTER = (
    '<script>setTimeout(function(){try{'
    'var ev;if(typeof KeyboardEvent!=="undefined"){'
    'ev=new KeyboardEvent("keydown",{code:"Enter",key:"Enter",bubbles:true});'
    '}else{ev=new Event("keydown");ev.code="Enter";}'
    'document.dispatchEvent(ev);'
    '}catch(e){console.log("login-key-error "+e);}},2500);</script></body>'
)


def main():
    dist = sys.argv[1] if len(sys.argv) > 1 else DIST
    out = sys.argv[2] if len(sys.argv) > 2 else OUT
    with open(dist, "rb") as f:
        original = f.read()
    if b"</body>" not in original:
        raise SystemExit("index.html 里没有 </body>")
    patched = original.replace(b"</body>", ENTER.encode("utf-8"), 1)
    server = None
    try:
        with open(dist, "wb") as f:
            f.write(patched)
        server = subprocess.Popen([sys.executable, SERVER, PORT],
                                  stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL)
        time.sleep(0.8)
        rc = subprocess.call([
            EXE, "--html", dist, "--hash", "#/login", "--base-url",
            "http://127.0.0.1:" + PORT, "--dump", out,
            "--width", "1280", "--height", "800", "--settle", "12000",
        ])
        print("login smoke exit=%d out=%s" % (rc, out))
        return rc
    finally:
        with open(dist, "wb") as f:
            f.write(original)
        if server is not None:
            server.terminate()
            try:
                server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                server.kill()


if __name__ == "__main__":
    raise SystemExit(main())
