import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from run_wpt_ci import classify_crashtest, classify_output, select_cases


class ShardingTests(unittest.TestCase):
    def test_all_cases_are_assigned_once(self):
        with tempfile.TemporaryDirectory() as directory:
            scope = Path(directory) / "scope.txt"
            scope.write_text("# comment\n" + "".join(f"a/{i}.html\n" for i in range(11)),
                             encoding="utf-8")
            shards = [select_cases(scope, index, 4) for index in range(4)]
            self.assertEqual(len(set().union(*map(set, shards))), 11)
            self.assertEqual(sum(map(len, shards)), 11)
            with self.assertRaises(ValueError):
                select_cases(scope, 4, 4)
            self.assertEqual(select_cases(scope, 0, 1, "a/2.html"), ["a/2.html"])
            with self.assertRaises(ValueError):
                select_cases(scope, 0, 2, "a/2.html")
            with self.assertRaises(ValueError):
                select_cases(scope, 0, 1, "outside.html")
            scope.write_text("html/dom/reflection-original.html\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                select_cases(scope, 0, 1, "html/dom/reflection-original.html")
            scope.write_text("a.html\na.html\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                select_cases(scope, 0, 1)


class ResultTests(unittest.TestCase):
    def test_crashtest_requires_loaded_page_and_successful_render(self):
        path = "dom/nodes/example-crash.html"
        stderr = "[main] HTTP 文档最终 URL：http://127.0.0.1:8124/" + path + "（charset=utf-8）"
        stdout = "[main] 已导出 screenshot.png"
        self.assertEqual(classify_crashtest(stdout, stderr, path, 8124, 0)["status"], "pass")
        self.assertEqual(classify_crashtest(stdout, stderr, path, 8124, 1)["status"], "crash")
        self.assertEqual(classify_crashtest(stdout, "", path, 8124, 0)["status"], "no_result")
        self.assertEqual(classify_crashtest("", stderr, path, 8124, 0)["status"], "no_result")
        official = stderr.replace("http://127.0.0.1:8124", "http://web-platform.test:8000")
        self.assertEqual(classify_crashtest(stdout, official, path, 8124, 0,
                                            "http://web-platform.test:8000")["status"], "pass")

    def test_requires_successful_harness_and_nonempty_completion(self):
        template = '[console:0] WPT_END\t{{"f":"/a.html","total":2,"pass":{},"hs":{}}}'
        self.assertEqual(classify_output(template.format(2, 0), "a.html", 0)["status"], "pass")
        self.assertEqual(classify_output(template.format(1, 0), "a.html", 0)["status"],
                         "invalid_result")
        self.assertEqual(classify_output(template.format(2, 1), "a.html", 0)["status"], "fail")
        self.assertEqual(classify_output(template.format(2, 0), "a.html", 1)["status"], "crash")
        self.assertEqual(classify_output(template.format(2, 0), "b.html", 0)["status"], "no_result")
        self.assertEqual(classify_output('WPT_END\t{"f":"/a.html","total":0,"pass":0,"hs":0}',
                                         "a.html", 0)["status"], "invalid_result")
        self.assertEqual(classify_output("WPT_END\t{", "a.html", 0)["status"], "invalid_result")
        self.assertEqual(classify_output((template.format(2, 0) + "\n") * 2,
                                         "a.html", 0)["status"], "invalid_result")
        output = ('WPTT\t{"f":"/a.html","n":"failure","s":1,"m":"detail"}\n'
                  + template.format(1, 0))
        self.assertEqual(classify_output(output, "a.html", 0)["failures"][0]["n"], "failure")
        self.assertEqual(classify_output(output.replace('"pass":1', '"pass":2'),
                                         "a.html", 0)["status"], "invalid_result")

    def test_unicode_line_separators_in_test_name(self):
        test = {"f": "/a.html", "n": "one\u0085two\u2028three", "s": 1, "m": ""}
        output = ("WPTT\t" + json.dumps(test, ensure_ascii=False) + "\r\n"
                  + 'WPT_END\t{"f":"/a.html","total":1,"pass":0,"hs":0}\r\n')
        result = classify_output(output, "a.html", 0)
        self.assertEqual(result["status"], "fail")
        self.assertEqual(result["failures"][0]["n"], test["n"])

    def test_failure_stack_is_preserved(self):
        output = ('WPTT\t{"f":"/a.html","i":0,"n":"failure","s":1,"m":"detail"}\n'
                  'WPTS\t{"f":"/a.html","i":0,"stack":"at test.js:42"}\n'
                  'WPT_END\t{"f":"/a.html","total":1,"pass":0,"hs":0}\n')
        result = classify_output(output, "a.html", 0)
        self.assertEqual(result["failures"][0]["stack"], "at test.js:42")
        self.assertEqual(classify_output(output.replace('"stack":"at test.js:42"', '"stack":'),
                                         "a.html", 0)["status"], "invalid_result")

    def test_dom_snapshot_is_diagnostic_only(self):
        output = ('WPTT\t{"f":"/a.html","n":"failure","s":1}\n'
                  'WPT_END\t{"f":"/a.html","total":1,"pass":0,"hs":0}\n'
                  'WPT_DOM\t{"f":"/a.html","queryCount":1,"query":["html"],'
                  '"allCount":2,"all":["html","body"]}\n')
        result = classify_output(output, "a.html", 0)
        self.assertEqual(result["status"], "fail")
        self.assertEqual(result["dom_snapshot"]["all"], ["html", "body"])
        self.assertNotIn("dom_snapshot",
                         classify_output(output.replace('WPT_DOM\t{', 'WPT_DOM\t{bad'), "a.html", 0))

    @unittest.skipUnless(shutil.which("node"), "Node.js is required for reporter validation")
    def test_reporter_keeps_long_records_within_console_limit(self):
        reporter = Path(__file__).with_name("wpt_report.js")
        script = """
global.location = {pathname: '/a.html'};
global.document = {
    querySelectorAll: () => [{localName: 'html'}],
    all: [{localName: 'html'}, {localName: 'body'}]
};
global.setup = options => { global.reporterOptions = options; };
global.add_completion_callback = callback => callback(
    [{name: '\\x00'.repeat(1000), status: 1, message: '\\x00'.repeat(1000),
      stack: '\\x00'.repeat(1000)}, {name: 'pass', status: 0}],
    {status: 0, message: ''});
require(process.argv[1]);
if (global.reporterOptions.output !== false) throw new Error('HTML output was not disabled');
"""
        output = subprocess.run(["node", "-e", script, str(reporter.resolve())],
                                capture_output=True, text=True, check=True).stdout
        self.assertTrue(all(len(line.encode("utf-8")) <= 2000 for line in output.splitlines()))
        result = classify_output(output, "a.html", 0)
        self.assertEqual(result["status"], "fail")
        self.assertEqual(len(result["failures"][0]["n"]), 128)
        self.assertEqual(len(result["failures"][0]["stack"]), 240)
        self.assertEqual(result["pass"], 1)
        self.assertEqual(len(result["failures"]), 1)
        self.assertEqual(result["dom_snapshot"]["query"], ["html"])
        self.assertEqual(result["dom_snapshot"]["all"], ["html", "body"])
        self.assertEqual(sum('WPTT\t' in line for line in output.splitlines()), 2)


class RunnerTests(unittest.TestCase):
    @unittest.skipIf(os.name == "nt", "fixture executable uses a Unix shebang")
    def test_command_writes_results_and_returns_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            engine = root / "engine"
            engine.write_text(
                "#!/usr/bin/env python3\n"
                "import json, os, sys\n"
                "from urllib.parse import urlparse\n"
                "url = urlparse(sys.argv[sys.argv.index('--html') + 1])\n"
                "if os.environ.get('EXPECTED_ORIGIN') and "
                "url.scheme + '://' + url.netloc != os.environ['EXPECTED_ORIGIN']:\n"
                "    sys.exit(2)\n"
                "path = url.path\n"
                "if path == '/fail.html':\n"
                "    print('WPTT\\t' + json.dumps({'f': path, 's': 1, 'n': 'failure'}))\n"
                "print('WPT_END\\t' + json.dumps({'f': path, 'total': 1, "
                "'pass': int(path != '/fail.html'), 'hs': 0}))\n",
                encoding="utf-8")
            engine.chmod(0o755)
            scope = root / "scope.txt"
            scope.write_text("pass.html\nfail.html\nhtml/dom/reflection-original.html\n",
                             encoding="utf-8")
            output = root / "result.json"
            runner = Path(__file__).with_name("run_wpt_ci.py")
            completed = subprocess.run(
                [sys.executable, str(runner), "--scope", str(scope), "--exe", str(engine),
                 "--out", str(output), "--shard", "0", "--shards", "1"],
                capture_output=True, text=True, timeout=10)
            self.assertEqual(completed.returncode, 1, completed.stderr)
            self.assertEqual([result["status"] for result in
                              json.loads(output.read_text(encoding="utf-8"))["results"]],
                             ["pass", "fail", "not_test"])
            completed = subprocess.run(
                [sys.executable, str(runner), "--scope", str(scope), "--exe", str(engine),
                 "--out", str(output), "--shard", "0", "--shards", "1",
                 "--case", "pass.html"],
                capture_output=True, text=True, timeout=10)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual([result["path"] for result in
                              json.loads(output.read_text(encoding="utf-8"))["results"]],
                             ["pass.html"])
            completed = subprocess.run(
                [sys.executable, str(runner), "--scope", str(scope), "--exe", str(engine),
                 "--out", str(output), "--shard", "0", "--shards", "1",
                 "--case", "pass.html", "--base-url", "http://web-platform.test:8000"],
                capture_output=True, text=True, timeout=10,
                env={**os.environ, "EXPECTED_ORIGIN": "http://web-platform.test:8000"})
            self.assertEqual(completed.returncode, 0, completed.stderr)
            completed = subprocess.run(
                [sys.executable, str(runner), "--scope", str(scope), "--exe", str(engine),
                 "--out", str(output), "--shard", "0", "--shards", "1",
                 "--base-url", "http://example.test/path"],
                capture_output=True, text=True, timeout=10)
            self.assertNotEqual(completed.returncode, 0)


if __name__ == "__main__":
    unittest.main()
