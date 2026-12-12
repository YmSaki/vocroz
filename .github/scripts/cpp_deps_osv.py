# SPDX-License-Identifier: AGPL-3.0-only
"""C++ の外部ライブラリ（cmake/*.cmake の FetchContent_Declare）の既知の脆弱性を OSV で確かめる。

.github/workflows/cpp-deps-audit.yml が毎月動かし、該当があれば Issue を作る。
ライブラリとバージョンの一覧は別に持たず、cmake/*.cmake から読む。一覧を二重に持つと、
バージョンを上げたときに片方だけが古いまま残り、確かめていないのに確かめたことになるため。

OSV（https://osv.dev）の API は無料で鍵が要らない。C/C++ のライブラリは、OSV では
Git のリポジトリ（エコシステム GIT）として記録され、影響の範囲はコミットで書かれている。
OSV の「影響を受けるタグ」の一覧は、リリースのタグが別のブランチにあると漏れることがある
（例: libsodium の安定版のタグ）。そこで、リポジトリの記録をすべて取り、固定したコミットが
影響の範囲に入るかを、手元に取得した履歴（git merge-base --is-ancestor）で判定する。
判定できないもの（範囲がない、コミットが履歴にない）は、見落とさないよう「要確認」として報告する。

標準ライブラリだけで動く（CI のランナーに追加のパッケージを入れずに済ませるため）。

使い方:
  python3 .github/scripts/cpp_deps_osv.py --cmake-dir cmake --report report.md
終了コード: 0 は確かめ終えた（該当の有無は --report と GITHUB_OUTPUT の findings で返す）、
1 は確かめられなかった（取得や問い合わせの失敗）。確かめられなかった月を「該当なし」と
取り違えないよう、失敗はワークフローの失敗として残す。
"""

from __future__ import annotations

import argparse
import dataclasses
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import urllib.request

OSV_QUERY_URL = "https://api.osv.dev/v1/query"
OSV_VULN_PAGE = "https://osv.dev/vulnerability/"
# OSV の API の応答が遅いときに、ワークフローの上限まで待ち続けないための時間。
HTTP_TIMEOUT_SECONDS = 60

_GIT_SHA = re.compile(r"^[0-9a-f]{40}$")
# GitHub のリリースの添付ファイルと、タグのアーカイブ。どちらもタグ名からリポジトリのコミットを引ける。
_GITHUB_RELEASE_URL = re.compile(
    r"^https://github\.com/([^/]+)/([^/]+)/releases/download/([^/]+)/")
_GITHUB_TAG_ARCHIVE_URL = re.compile(
    r"^https://github\.com/([^/]+)/([^/]+)/archive/refs/tags/(.+?)\.(?:tar\.gz|tar\.xz|zip)$")
_NUGET_URL = re.compile(
    r"^https://api\.nuget\.org/v3-flatcontainer/([^/]+)/([^/]+)/")


@dataclasses.dataclass
class Dependency:
    """cmake/*.cmake で固定した外部ライブラリ 1 つ。"""

    name: str  # FetchContent_Declare の名前
    source_file: str  # 宣言した cmake のファイル名
    repo: str | None = None  # Git のリポジトリの URL（normalize_repo で比べられる形にしたもの）
    repo_as_written: str | None = None  # cmake に書いたままの URL（OSV の名前の表記揺れに備える）
    ref: str | None = None  # 固定したタグかコミット
    commit: str | None = None  # 解決したコミット（resolve_commits が埋める）
    nuget: tuple[str, str] | None = None  # NuGet のパッケージ名とバージョン
    via: str | None = None  # サブモジュールなら、それを含むライブラリの名前

    def label(self) -> str:
        if self.nuget:
            return f"{self.nuget[0]} {self.nuget[1]}"
        ref = self.ref or ""
        short = ref[:12] if _GIT_SHA.match(ref) else ref
        return f"{self.repo} {short}".strip()


@dataclasses.dataclass
class Finding:
    """固定したバージョンに当てはまる、または当てはまるか判定できなかった OSV の記録。"""

    dependency: Dependency
    vuln_id: str
    summary: str
    certain: bool  # True: 影響の範囲に入る。False: 判定できず要確認
    reason: str


def normalize_repo(url: str) -> str:
    """リポジトリの URL を比べられる形にする（大文字小文字、末尾の .git と / を無視する）。"""
    url = url.strip().rstrip("/")
    if url.endswith(".git"):
        url = url[: -len(".git")]
    return url.lower()


def _strip_comment(line: str) -> tuple[str, str]:
    """CMake の行を、コードと行末のコメントに分ける。引用符の中の # はコメントとみなさない。"""
    in_quote = False
    for i, ch in enumerate(line):
        if ch == '"':
            in_quote = not in_quote
        elif ch == "#" and not in_quote:
            return line[:i], line[i + 1:].strip()
    return line, ""


def _calls(text: str, command: str) -> list[list[str]]:
    """CMake のコマンドの呼び出しを、引数の並びとして取り出す（コメントは除く）。"""
    code = "\n".join(_strip_comment(line)[0] for line in text.splitlines())
    result = []
    for match in re.finditer(rf"\b{command}\s*\(", code, re.IGNORECASE):
        depth, i = 1, match.end()
        while i < len(code) and depth:
            depth += {"(": 1, ")": -1}.get(code[i], 0)
            i += 1
        result.append(re.findall(r'"[^"]*"|[^\s()]+', code[match.end(): i - 1]))
    return result


def _expand(value: str, variables: dict[str, str]) -> str:
    value = value.strip('"')
    return re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m.group(1), m.group(0)), value)


def _keyword_values(args: list[str], keyword: str) -> list[str]:
    """FetchContent_Declare の引数から、キーワードに続く値を次のキーワードまで取り出す。"""
    values, taking = [], False
    for arg in args:
        if re.fullmatch(r"[A-Z][A-Z0-9_]+", arg):
            taking = arg == keyword
        elif taking:
            values.append(arg)
    return values


def parse_cmake_file(path: pathlib.Path) -> list[Dependency]:
    """1 つの cmake のファイルから、FetchContent_Declare で固定したライブラリを読む。"""
    text = path.read_text(encoding="utf-8")
    variables = {}
    for args in _calls(text, "set"):
        if len(args) == 2:
            variables[args[0]] = args[1].strip('"')
    # タグで浅く取得したものは、vocroz_verify_git_revision() でコミットを別に検査している
    # （cmake/ExternalSources.cmake）。そのコミットを固定したバージョンとして使う。
    verified = {
        args[0].lower(): _expand(args[2], variables)
        for args in _calls(text, "vocroz_verify_git_revision") if len(args) >= 3
    }
    dependencies = []
    for args in _calls(text, "FetchContent_Declare"):
        dep = Dependency(name=args[0], source_file=path.name)
        git_repo = _keyword_values(args, "GIT_REPOSITORY")
        git_tag = _keyword_values(args, "GIT_TAG")
        urls = [_expand(u, variables) for u in _keyword_values(args, "URL")]
        if git_repo:
            dep.repo_as_written = _expand(git_repo[0], variables)
            dep.repo = normalize_repo(dep.repo_as_written)
            dep.ref = _expand(git_tag[0], variables) if git_tag else None
            dep.commit = verified.get(dep.name.lower())
        for url in urls:
            if m := _GITHUB_RELEASE_URL.match(url) or _GITHUB_TAG_ARCHIVE_URL.match(url):
                dep.repo_as_written = f"https://github.com/{m.group(1)}/{m.group(2)}"
                dep.repo = normalize_repo(dep.repo_as_written)
                dep.ref = m.group(3)
                break
            if m := _NUGET_URL.match(url):
                dep.nuget = (m.group(1), m.group(2))
                break
        if not dep.repo and not dep.nuget:
            raise ValueError(f"{path.name}: {dep.name} の取得元からバージョンを読めない")
        dependencies.append(dep)
    return dependencies


def parse_cmake_dir(cmake_dir: pathlib.Path) -> list[Dependency]:
    dependencies = []
    for path in sorted(cmake_dir.glob("*.cmake")):
        dependencies.extend(parse_cmake_file(path))
    return dependencies


class GitHistory:
    """ライブラリのリポジトリの履歴。コミットの前後関係の判定とサブモジュールの読み取りに使う。

    ファイルの中身は要らないので、コミットだけを取得する（--filter=tree:0）。JUCE のように
    履歴が大きいリポジトリでも短時間で取得できる。ツリーとファイルは要るときだけ遅れて取得される。
    """

    def __init__(self, work_dir: pathlib.Path):
        self._work_dir = work_dir
        self._clones: dict[str, pathlib.Path] = {}

    def clone(self, repo: str) -> pathlib.Path:
        if repo not in self._clones:
            path = self._work_dir / f"repo{len(self._clones)}"
            _git(["clone", "--quiet", "--bare", "--filter=tree:0", repo, str(path)])
            self._clones[repo] = path
        return self._clones[repo]

    def resolve(self, repo: str, ref: str) -> str:
        return _git(["rev-parse", f"{ref}^{{commit}}"], self.clone(repo)).strip()

    def is_ancestor(self, repo: str, ancestor: str, commit: str) -> bool | None:
        """ancestor が commit の祖先（同じコミットを含む）なら True。履歴にないコミットなら None。"""
        git_dir = self.clone(repo)
        result = subprocess.run(
            ["git", "merge-base", "--is-ancestor", ancestor, commit],
            cwd=git_dir, capture_output=True, text=True, check=False)
        if result.returncode in (0, 1):
            return result.returncode == 0
        return None

    def submodules(self, repo: str, commit: str) -> list[tuple[str, str]]:
        """コミットが固定しているサブモジュールの、リポジトリの URL とコミットの組。"""
        git_dir = self.clone(repo)
        try:
            gitmodules = _git(["show", f"{commit}:.gitmodules"], git_dir)
        except subprocess.CalledProcessError:
            return []
        modules: dict[str, dict[str, str]] = {}
        for match in re.finditer(r'^\s*\[submodule "([^"]+)"\]|^\s*(path|url)\s*=\s*(\S+)',
                                 gitmodules, re.MULTILINE):
            if match.group(1):
                current = modules.setdefault(match.group(1), {})
            else:
                current[match.group(2)] = match.group(3)
        result = []
        for module in modules.values():
            if "path" not in module or "url" not in module:
                continue
            entry = _git(["ls-tree", commit, "--", module["path"]], git_dir).split()
            if len(entry) >= 3 and entry[1] == "commit":
                result.append((normalize_repo(module["url"]), entry[2]))
        return result


def _git(args: list[str], cwd: pathlib.Path | None = None) -> str:
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True,
                          check=True).stdout


def resolve_commits(dependencies: list[Dependency], history: GitHistory) -> list[Dependency]:
    """各ライブラリの固定したコミットを解決し、サブモジュールで固定したライブラリを加える。

    libsodium はラッパー（robinlinden/libsodium-cmake）のサブモジュールとして固定されているので、
    ラッパーのコミットだけを見ると libsodium 本体の脆弱性を見落とす。
    """
    result = []
    for dep in dependencies:
        result.append(dep)
        if not dep.repo:
            continue
        if not dep.commit:
            dep.commit = history.resolve(dep.repo, dep.ref or "HEAD")
        for sub_repo, sub_commit in history.submodules(dep.repo, dep.commit):
            result.append(Dependency(name=sub_repo.rsplit("/", 1)[-1], source_file=dep.source_file,
                                     repo=sub_repo, repo_as_written=sub_repo, ref=sub_commit,
                                     commit=sub_commit, via=dep.repo.rsplit("/", 1)[-1]))
    return result


def osv_query(payload: dict) -> list[dict]:
    """OSV の /v1/query に問い合わせ、ページをたどってすべての記録を返す。"""
    vulns, page_token = [], None
    while True:
        body = dict(payload, **({"page_token": page_token} if page_token else {}))
        request = urllib.request.Request(
            OSV_QUERY_URL, data=json.dumps(body).encode(), method="POST",
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=HTTP_TIMEOUT_SECONDS) as response:
            data = json.load(response)
        vulns.extend(data.get("vulns", []))
        page_token = data.get("next_page_token")
        if not page_token:
            return vulns


def repo_name_variants(dep: Dependency) -> list[str]:
    """OSV に問い合わせるリポジトリの名前の表記。

    OSV の GIT のパッケージ名は記録ごとに表記が揺れる（JUCE は小文字、.git の有無など）。
    API は名前を完全一致で比べるので、よくある表記をすべて問い合わせる。
    """
    names = [dep.repo, dep.repo + ".git"]
    if dep.repo_as_written:
        written = dep.repo_as_written.rstrip("/")
        names += [written, written.removesuffix(".git"), written.removesuffix(".git") + ".git"]
    return list(dict.fromkeys(names))


def evaluate(vuln: dict, repo: str, commit: str, history: GitHistory) -> tuple[bool, bool, str]:
    """OSV の記録が、固定したコミットに当てはまるかを判定する。

    戻り値は (当てはまる可能性があるか, 確かか, 理由)。判定できないときは、
    見落とすより確かめる手間を選び、当てはまる可能性ありとして報告する。
    """
    ranges = [
        r for affected in vuln.get("affected", []) for r in affected.get("ranges", [])
        if r.get("type") == "GIT" and normalize_repo(r.get("repo", "")) == repo
    ]
    if not ranges:
        return True, False, "この記録には、このリポジトリのコミットの範囲がない"
    unknown = []
    for events_range in ranges:
        introduced, fixed, last_affected = [], [], []
        for event in events_range.get("events", []):
            for key, bucket in (("introduced", introduced), ("fixed", fixed),
                                ("last_affected", last_affected)):
                if key in event:
                    bucket.append(event[key])

        def ancestor(a: str, b: str) -> bool:
            answer = history.is_ancestor(repo, a, b)
            if answer is None:
                unknown.append(a if a != commit else b)
                return False
            return answer

        started = any(i == "0" or ancestor(i, commit) for i in introduced)
        ended = any(ancestor(f, commit) for f in fixed)
        within_last = (not last_affected) or any(ancestor(commit, la) for la in last_affected)
        if started and not ended and within_last:
            if unknown:
                break
            return True, True, "固定したコミットが影響の範囲に入る（修正のコミットを含まない）"
    if unknown:
        return True, False, f"範囲のコミット {unknown[0][:12]} が履歴にないので判定できない"
    return False, True, ""


def audit(dependencies: list[Dependency], history: GitHistory) -> list[Finding]:
    findings = []
    for dep in dependencies:
        if dep.nuget:
            # NuGet は OSV がバージョンの範囲で判定できるので、そのまま使う。
            for vuln in osv_query({"package": {"name": dep.nuget[0], "ecosystem": "NuGet"},
                                   "version": dep.nuget[1]}):
                findings.append(Finding(dep, vuln["id"], _summary(vuln), True,
                                        "OSV がこのバージョンを影響ありとしている"))
            continue
        seen = set()
        candidates = []
        for name in repo_name_variants(dep):
            candidates += osv_query({"package": {"name": name, "ecosystem": "GIT"}})
        # 記録のリポジトリの URL が取得元と違う（ミラーなど）場合に備えて、コミットでも問い合わせる。
        # OSV がコミットで当てはまるとした記録は、そのまま当てはまるとみなす。
        by_commit = osv_query({"commit": dep.commit})
        for vuln in by_commit:
            if vuln["id"] not in seen and not vuln.get("withdrawn"):
                seen.add(vuln["id"])
                findings.append(Finding(dep, vuln["id"], _summary(vuln), True,
                                        "OSV がこのコミットを影響ありとしている"))
        for vuln in candidates:
            if vuln["id"] in seen or vuln.get("withdrawn"):
                continue
            seen.add(vuln["id"])
            hit, certain, reason = evaluate(vuln, dep.repo, dep.commit, history)
            if hit:
                findings.append(Finding(dep, vuln["id"], _summary(vuln), certain, reason))
    return findings


def _summary(vuln: dict) -> str:
    text = vuln.get("summary") or vuln.get("details") or ""
    text = " ".join(text.split())
    return text[:200] + ("…" if len(text) > 200 else "")


def render_report(dependencies: list[Dependency], findings: list[Finding]) -> str:
    lines = [
        "<!-- このレポートは .github/workflows/cpp-deps-audit.yml が毎月作る。 -->",
        "",
        "C++ の外部ライブラリ（`cmake/*.cmake`）の固定したバージョンを OSV（https://osv.dev）で確かめた結果です。",
        "",
    ]
    if findings:
        lines += [
            "## 該当",
            "",
            "「要確認」は、OSV の記録からは固定したバージョンが影響を受けるか判定できなかったものです。",
            "記録を読み、影響がなければこの Issue に理由を書いて閉じてください。影響があれば、",
            "`cmake/<ライブラリ名>.cmake` のバージョンを上げる Issue を立ててください。",
            "VOCROZ のどの部分がどう攻撃されうるかの分析は、公開の Issue ではなく SECURITY.md の",
            "非公開の窓口で扱ってください。",
            "",
            "| ライブラリ | 固定したバージョン | 記録 | 判定 | 理由 | 概要 |",
            "| --- | --- | --- | --- | --- | --- |",
        ]
        for f in findings:
            name = f.dependency.name + (f"（{f.dependency.via} が固定するサブモジュール）"
                                        if f.dependency.via else "")
            verdict = "該当" if f.certain else "要確認"
            summary = f.summary.replace("|", "\\|")
            lines.append(f"| {name} | `{f.dependency.label()}` | [{f.vuln_id}]({OSV_VULN_PAGE}"
                         f"{f.vuln_id}) | {verdict} | {f.reason} | {summary} |")
        lines.append("")
    else:
        lines += ["該当はありませんでした。", ""]
    lines += ["## 確かめたライブラリ", "", "| ライブラリ | 宣言 | 固定したバージョン | コミット |",
              "| --- | --- | --- | --- |"]
    for dep in dependencies:
        name = dep.name + (f"（{dep.via} が固定するサブモジュール）" if dep.via else "")
        lines.append(f"| {name} | `cmake/{dep.source_file}` | `{dep.label()}` | "
                     f"{('`' + dep.commit[:12] + '`') if dep.commit else '-'} |")
    lines += [
        "",
        "OSV は C/C++ のライブラリをすべて網羅してはいません。記録がないことは脆弱性がないことを意味しないので、",
        "暗号と外部入力を扱うライブラリ（libsodium、noise-c、libsrtp、libopus、miniupnpc、nlohmann/json）は",
        "リリースノートも合わせて確かめてください。",
    ]
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cmake-dir", type=pathlib.Path, default=pathlib.Path("cmake"))
    parser.add_argument("--report", type=pathlib.Path, required=True)
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory() as work_dir:
            history = GitHistory(pathlib.Path(work_dir))
            dependencies = resolve_commits(parse_cmake_dir(args.cmake_dir), history)
            findings = audit(dependencies, history)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        detail = getattr(error, "stderr", "") or ""
        print(f"確かめられなかった: {error} {detail}", file=sys.stderr)
        return 1
    args.report.write_text(render_report(dependencies, findings), encoding="utf-8")
    print(f"{len(dependencies)} 個のライブラリを確かめ、{len(findings)} 件が該当した")
    if output := os.environ.get("GITHUB_OUTPUT"):
        with open(output, "a", encoding="utf-8") as stream:
            stream.write(f"findings={len(findings)}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
