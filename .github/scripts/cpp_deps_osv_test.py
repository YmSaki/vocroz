# SPDX-License-Identifier: AGPL-3.0-only
"""cpp_deps_osv.py の単体テスト。ネットワークと git を使わずに、読み取りと判定の規則を確かめる。

.github/workflows/cpp-deps-audit.yml が、問い合わせの前に毎回動かす。
  python3 .github/scripts/cpp_deps_osv_test.py
"""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import cpp_deps_osv as osv  # noqa: E402

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
REPO = "https://github.com/example/lib"


class FakeHistory:
    """コミットの前後関係を、親の一覧で与える履歴。一覧にないコミットは履歴にないものとする。"""

    def __init__(self, parents: dict[str, list[str]]):
        self._parents = parents

    def is_ancestor(self, repo, ancestor, commit):
        if ancestor not in self._parents or commit not in self._parents:
            return None
        stack = [commit]
        while stack:
            current = stack.pop()
            if current == ancestor:
                return True
            stack.extend(self._parents[current])
        return False


# a ← b ← c ← d の一直線の履歴と、b から分かれた安定版のブランチ s1 ← s2。
HISTORY = FakeHistory({"a": [], "b": ["a"], "c": ["b"], "d": ["c"], "s1": ["b"], "s2": ["s1"]})


def vuln(events, repo=REPO):
    return {"id": "TEST-1", "affected": [{"ranges": [{"type": "GIT", "repo": repo,
                                                       "events": events}]}]}


class ParseCmakeTest(unittest.TestCase):
    def parse(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "lib.cmake"
            path.write_text(text, encoding="utf-8")
            return osv.parse_cmake_file(path)

    def test_reads_git_commit_and_ignores_comments(self):
        (dep,) = self.parse("""
  FetchContent_Declare(lib
    GIT_REPOSITORY https://github.com/Example/Lib.git
    GIT_TAG 0123456789abcdef0123456789abcdef01234567  # v1.2.3
    SYSTEM)  # 外部ヘッダーの警告を出さない（括弧の入ったコメント）
""")
        self.assertEqual(dep.name, "lib")
        self.assertEqual(dep.repo, "https://github.com/example/lib")
        self.assertEqual(dep.ref, "0123456789abcdef0123456789abcdef01234567")

    def test_uses_verified_commit_for_shallow_tag(self):
        (dep,) = self.parse("""
  set(LIB_TAG 2.0.0)
  set(LIB_COMMIT 89abcdef0123456789abcdef0123456789abcdef)
  FetchContent_Declare(lib
    GIT_REPOSITORY https://github.com/example/lib.git
    GIT_TAG ${LIB_TAG}
    GIT_SHALLOW TRUE)
  vocroz_verify_git_revision(LIB "${lib_SOURCE_DIR}" ${LIB_COMMIT})
""")
        self.assertEqual(dep.ref, "2.0.0")
        self.assertEqual(dep.commit, "89abcdef0123456789abcdef0123456789abcdef")

    def test_reads_tag_from_github_release_and_archive_urls(self):
        release, archive = self.parse("""
  FetchContent_Declare(a
    URL https://github.com/example/a/releases/download/v1.5.2/a-1.5.2.tar.gz
        https://mirror.example.org/a-1.5.2.tar.gz
    URL_HASH SHA256=00)
  FetchContent_Declare(b
    URL https://github.com/example/b/archive/refs/tags/v1.15.2.tar.gz)
""")
        self.assertEqual((release.repo, release.ref), ("https://github.com/example/a", "v1.5.2"))
        self.assertEqual((archive.repo, archive.ref), ("https://github.com/example/b", "v1.15.2"))

    def test_reads_nuget_package_with_variable(self):
        (dep,) = self.parse("""
  set(PKG_VERSION 1.0.3912.50)
  FetchContent_Declare(pkg
    URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${PKG_VERSION}/microsoft.web.webview2.${PKG_VERSION}.nupkg)
""")
        self.assertEqual(dep.nuget, ("microsoft.web.webview2", "1.0.3912.50"))

    def test_rejects_source_without_version(self):
        # 読めない取得元を黙って飛ばすと、確かめていないライブラリが残るので失敗させる。
        with self.assertRaises(ValueError):
            self.parse("FetchContent_Declare(x URL https://example.org/x.tar.gz)")

    def test_reads_every_declaration_in_repository(self):
        # cmake/*.cmake の書き方が変わって読めなくなったら、ここで気づく。
        declared = sum(path.read_text(encoding="utf-8").count("FetchContent_Declare(")
                       for path in (REPO_ROOT / "cmake").glob("*.cmake"))
        dependencies = osv.parse_cmake_dir(REPO_ROOT / "cmake")
        self.assertEqual(len(dependencies), declared)
        self.assertTrue(all(d.repo or d.nuget for d in dependencies))


class EvaluateTest(unittest.TestCase):
    def test_affected_when_fix_is_not_in_history_of_pinned_commit(self):
        hit, certain, _ = osv.evaluate(vuln([{"introduced": "0"}, {"fixed": "d"}]), REPO, "c",
                                       HISTORY)
        self.assertEqual((hit, certain), (True, True))

    def test_not_affected_when_fix_is_ancestor(self):
        hit, _, _ = osv.evaluate(vuln([{"introduced": "0"}, {"fixed": "b"}]), REPO, "c", HISTORY)
        self.assertFalse(hit)

    def test_not_affected_before_introduced(self):
        hit, _, _ = osv.evaluate(vuln([{"introduced": "c"}, {"fixed": "d"}]), REPO, "b", HISTORY)
        self.assertFalse(hit)

    def test_release_branch_without_fix_is_affected(self):
        # OSV の影響を受けるタグの一覧から漏れやすい、別のブランチのリリース（libsodium の安定版など）。
        hit, certain, _ = osv.evaluate(vuln([{"introduced": "0"}, {"fixed": "d"}]), REPO, "s2",
                                       HISTORY)
        self.assertEqual((hit, certain), (True, True))

    def test_last_affected_bounds_range(self):
        events = [{"introduced": "a"}, {"last_affected": "b"}]
        self.assertTrue(osv.evaluate(vuln(events), REPO, "b", HISTORY)[0])
        self.assertFalse(osv.evaluate(vuln(events), REPO, "c", HISTORY)[0])

    def test_unknown_commit_is_reported_as_uncertain(self):
        hit, certain, _ = osv.evaluate(vuln([{"introduced": "0"}, {"fixed": "zzz"}]), REPO, "c",
                                       HISTORY)
        self.assertEqual((hit, certain), (True, False))

    def test_record_without_range_for_repo_is_reported_as_uncertain(self):
        hit, certain, _ = osv.evaluate(
            vuln([{"introduced": "0"}], repo="https://github.com/other/fork"), REPO, "c", HISTORY)
        self.assertEqual((hit, certain), (True, False))

    def test_repo_comparison_ignores_case_and_git_suffix(self):
        hit, certain, _ = osv.evaluate(
            vuln([{"introduced": "0"}, {"fixed": "d"}], repo="https://github.com/Example/Lib.git"),
            REPO, "c", HISTORY)
        self.assertEqual((hit, certain), (True, True))


class RepoNameVariantsTest(unittest.TestCase):
    def test_includes_written_and_normalized_forms(self):
        dep = osv.Dependency(name="juce", source_file="juce.cmake",
                             repo="https://github.com/juce-framework/juce",
                             repo_as_written="https://github.com/juce-framework/JUCE.git")
        names = osv.repo_name_variants(dep)
        for expected in ("https://github.com/juce-framework/juce",
                         "https://github.com/juce-framework/JUCE",
                         "https://github.com/juce-framework/JUCE.git"):
            self.assertIn(expected, names)


class RenderReportTest(unittest.TestCase):
    def test_lists_findings_and_all_checked_libraries(self):
        dep = osv.Dependency(name="lib", source_file="lib.cmake", repo=REPO, ref="v1",
                             commit="c" * 40)
        other = osv.Dependency(name="pkg", source_file="pkg.cmake", nuget=("pkg", "1.0"))
        report = osv.render_report([dep, other], [osv.Finding(dep, "CVE-1", "a | b", False, "r")])
        self.assertIn("[CVE-1](https://osv.dev/vulnerability/CVE-1)", report)
        self.assertIn("要確認", report)
        self.assertIn("a \\| b", report)  # 表の区切りを壊さない
        self.assertIn("`cmake/pkg.cmake`", report)

    def test_says_nothing_found_when_clean(self):
        dep = osv.Dependency(name="lib", source_file="lib.cmake", repo=REPO, ref="v1")
        self.assertIn("該当はありませんでした", osv.render_report([dep], []))


if __name__ == "__main__":
    unittest.main()
