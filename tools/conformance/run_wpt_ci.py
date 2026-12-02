#!/usr/bin/env python3
"""Run a deterministic shard of the existing WPT testharness scope."""

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.parse import urlsplit


CRASH_TESTS = frozenset({
    "dom/nodes/DOMImplementation-createDocument-with-null-browsing-context-crash.html",
    "dom/nodes/DOMImplementation-createHTMLDocument-with-null-browsing-context-crash.html",
})
SUPPORT_FILES = frozenset({"html/dom/reflection-original.html"})


def select_cases(scope, shard, shards, case=None):
    cases = [line.strip() for line in scope.read_text(encoding="utf-8").splitlines()
             if line.strip() and not line.lstrip().startswith("#")]
    if not cases or len(set(cases)) != len(cases):
        raise ValueError("scope must contain distinct test paths")
    if shards < 1 or not 0 <= shard < shards or shards > len(cases):
        raise ValueError("invalid shard index or count")
    if case is not None:
        if shards != 1 or shard != 0 or case not in cases or case in SUPPORT_FILES:
            raise ValueError("single case must be a test in the scope and use one shard")
        return [case]
    return cases[shard::shards]


def classify_output(output, path, returncode):
    if returncode != 0:
        return {"status": "crash", "exit_code": returncode}
    completions = []
    dom_snapshot = None
    failures = []
    failures_by_index = {}
    for line in output.split("\n"):
        line = line.rstrip("\r")
        if "WPT_DOM\t" in line:
            try:
                snapshot = json.loads(line.split("WPT_DOM\t", 1)[1])
            except json.JSONDecodeError:
                snapshot = None
            if isinstance(snapshot, dict) and snapshot.get("f") == "/" + path:
                dom_snapshot = snapshot
        if "WPTT\t" in line:
            try:
                test = json.loads(line.split("WPTT\t", 1)[1])
            except json.JSONDecodeError:
                return {"status": "invalid_result", "malformed_record": line[-400:]}
            if test.get("f") == "/" + path and test.get("s") != 0:
                failures.append(test)
                if type(test.get("i")) is int:
                    failures_by_index[test["i"]] = test
        if "WPTS\t" in line:
            try:
                stack = json.loads(line.split("WPTS\t", 1)[1])
            except json.JSONDecodeError:
                return {"status": "invalid_result", "malformed_record": line[-400:]}
            if stack.get("f") == "/" + path and stack.get("i") in failures_by_index:
                failures_by_index[stack["i"]]["stack"] = stack.get("stack", "")
        marker = "WPT_END\t"
        if marker not in line:
            continue
        try:
            record = json.loads(line.split(marker, 1)[1])
        except json.JSONDecodeError:
            return {"status": "invalid_result"}
        if record.get("f") == "/" + path:
            completions.append(record)
    if len(completions) != 1:
        return {"status": "no_result" if not completions else "invalid_result"}
    record = completions[0]
    total, passed, harness = record.get("total"), record.get("pass"), record.get("hs")
    if (type(total) is not int or type(passed) is not int or type(harness) is not int
            or total <= 0 or not 0 <= passed <= total):
        return {"status": "invalid_result", "completion": record}
    if len(failures) != total - passed:
        return {"status": "invalid_result", "completion": record,
                "failures": failures, "error": "failure record count does not match completion"}
    result = {
        "status": "pass" if harness == 0 and total == passed and not failures else "fail",
        "total": total,
        "pass": passed,
        "harness_status": harness,
        "harness_message": record.get("hm", ""),
        "failures": failures,
    }
    if dom_snapshot is not None:
        result["dom_snapshot"] = dom_snapshot
    return result


def classify_crashtest(output, stderr, path, port, returncode, base_url=None):
    if returncode != 0:
        return {"status": "crash", "exit_code": returncode, "type": "crashtest"}
    origin = base_url or f"http://127.0.0.1:{port}"
    expected = f"[main] HTTP 文档最终 URL：{origin}/{path}（"
    if expected not in stderr or "[main] 已导出 " not in output:
        return {"status": "no_result", "type": "crashtest"}
    return {"status": "pass", "type": "crashtest"}


def run_case(exe, path, port, settle, timeout, screenshot, base_url=None):
    origin = base_url or f"http://127.0.0.1:{port}"
    command = [str(exe), "--html", f"{origin}/{path}",
               "--dump", str(screenshot), "--dump-log", "--settle", str(settle),
               "--width", "800", "--height", "600"]
    with tempfile.TemporaryFile() as stdout_file, tempfile.TemporaryFile() as stderr_file:
        process = subprocess.Popen(command, stdout=stdout_file, stderr=stderr_file)
        timed_out = False
        try:
            process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
            if sys.platform == "win32":
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               check=False, timeout=10)
            if process.poll() is None:
                process.kill()
            process.wait(timeout=10)
        stdout_file.seek(0)
        stderr_file.seek(0)
        stdout, stderr = stdout_file.read(), stderr_file.read()
    if timed_out:
        return {"status": "timeout", "stderr": stderr.decode("utf-8", errors="replace")[-4000:]}
    stdout = stdout.decode("utf-8", errors="replace")
    stderr = stderr.decode("utf-8", errors="replace")
    result = (classify_crashtest(stdout, stderr, path, port, process.returncode, base_url)
              if path in CRASH_TESTS else classify_output(stdout, path, process.returncode))
    if result["status"] != "pass":
        result["stderr"] = stderr[-4000:]
        if result["status"] in ("crash", "no_result", "invalid_result"):
            result["stdout_tail"] = stdout[-4000:]
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", type=Path, required=True)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--shard", type=int, required=True)
    parser.add_argument("--shards", type=int, required=True)
    parser.add_argument("--case", help="run one test from the scope for diagnosis")
    parser.add_argument("--port", type=int, default=8124)
    parser.add_argument("--base-url", help="HTTP(S) origin of the WPT server")
    parser.add_argument("--settle", type=int, default=20000)
    parser.add_argument("--timeout", type=int, default=60)
    args = parser.parse_args()
    if not args.exe.is_file() or args.timeout <= 0 or args.settle <= 0:
        parser.error("executable must exist and timeout and settle must be positive")
    if args.base_url:
        try:
            url = urlsplit(args.base_url)
            valid = (url.scheme in ("http", "https") and url.hostname and url.port != 0
                     and not url.username and not url.password and not url.path
                     and not url.query and not url.fragment)
        except ValueError:
            valid = False
        if not valid:
            parser.error("base URL must be an HTTP(S) origin without a path or credentials")
    try:
        cases = select_cases(args.scope, args.shard, args.shards, args.case)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    results = []
    with tempfile.TemporaryDirectory(prefix="webglance-wpt-") as directory:
        for path in cases:
            result = ({"status": "not_test", "type": "support"} if path in SUPPORT_FILES
                      else run_case(args.exe.resolve(), path, args.port, args.settle,
                                    args.timeout, Path(directory) / "shot.png", args.base_url))
            result["path"] = path
            results.append(result)
            print(f"[{len(results)}/{len(cases)}] {path}: {result['status']}", flush=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"scope": str(args.scope), "shard": args.shard,
                                    "shards": args.shards, "results": results},
                                   ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return int(any(result["status"] not in ("pass", "not_test") for result in results))


if __name__ == "__main__":
    sys.exit(main())
