#!/usr/bin/env python3
"""review.py: everything of the pull request review that is not the model (.github/workflows/pr-review.yml).

  review.py prepare <dir>   decides whether the pull request is due, and writes what the model reads into <dir>
  review.py publish         checks the model's answer (RESULT) and posts it as one review

From the environment: GITHUB_REPOSITORY, PR, GH_TOKEN; prepare also MANUAL (true: started by hand), publish also HEAD_SHA.

The pull request's text and files are other people's: they are read here, never run, and nothing in them is taken for an
instruction. They are not checked out either, but written into <dir>, without links and without the files that would
configure Claude Code. Three stages and the look of the review follow iDroid's PR review (github.com/tiann/iDroid).
"""
import json, os, re, subprocess, sys

BOT = 'github-actions[bot]'
MARKER = re.compile(r'<!-- windroid-review:([0-9a-f]{40}) -->')
MAX_ROUNDS = 3  # reviews of one pull request that start by themselves; more only by hand
SKIP_LABEL = 'skip-review'
SEVERITIES = ['Blocker', 'Major', 'Minor', 'Nit']
SERIOUS = SEVERITIES[:2]  # these get a comment on their line; the others are in the text of the review only
LISTED = re.compile(r'^- \[(\w+)\] (.+) — `(.+):\d+`$', re.M)  # a finding in the text of a review, as listed() writes it
CONFIG = re.compile(r'(claude(\.local)?\.md|agents\.md|\.claude|\.claude\.json|\.mcp\.json)', re.I)
SECRET = re.compile(r'sk-ant-[A-Za-z0-9_-]{8}|gh[pousr]_[A-Za-z0-9]{20}|github_pat_[A-Za-z0-9_]{20}|-----BEGIN [A-Z ]*PRIVATE KEY-----')

TEXT = {
    'en': {
        'pass': 'Pass', 'needs_changes': 'Needs changes', 'needs_clarification': 'Needs clarification',
        'needs_evidence': 'Needs evidence', 'not_reviewed': 'Not reviewed', 'reviewed': 'Reviewed',
        'head': {'pass': '✅ All stages passed', 'needs_changes': '⚠️ Needs changes',
                 'needs_clarification': '❓ Needs clarification', 'needs_evidence': '📷 Needs a run on a phone or a screenshot'},
        'first': 'Review mode: initial', 'again': 'Review mode: follow-up',
        'requirement': 'Requirement', 'approach': 'Approach', 'code': 'Code', 'evidence': 'Evidence', 'suggestions': 'Suggestions',
        'questions': 'Questions', 'testing': 'Testing', 'fix': 'Suggested fix', 'none': 'No reportable code issues found.',
        'notrun': 'Not run (this review only reads; it never runs code of a pull request).',
        'outside': 'Findings outside the changed lines', 'small': 'Details of the minor findings',
        'old': 'Still open from earlier reviews, unchanged',
        'foot': 'An automatic review by Claude: advice, not a decision. It can be wrong; say so in a reply and the next round reads it.',
    },
    'zh': {
        'pass': '通过', 'needs_changes': '需要调整', 'needs_clarification': '需要澄清',
        'needs_evidence': '需要补充验证', 'not_reviewed': '未评审', 'reviewed': '已评审',
        'head': {'pass': '✅ 全部通过', 'needs_changes': '⚠️ 需要调整',
                 'needs_clarification': '❓ 需要澄清', 'needs_evidence': '📷 需要真机运行结果或截图'},
        'first': '评审模式：首次评审', 'again': '评审模式：复评',
        'requirement': '需求合理性', 'approach': '实现方向', 'code': '代码实现', 'evidence': '依据', 'suggestions': '建议',
        'questions': '待澄清问题', 'testing': '验证情况', 'fix': '修复建议', 'none': '未发现可报告的代码缺陷。',
        'notrun': '未运行（自动评审只读代码，不会执行 PR 中的代码）。',
        'outside': '不在改动行上的问题', 'small': '次要问题的说明',
        'old': '之前提出、仍未改动的问题',
        'foot': '由 Claude 自动评审，仅供参考，不代表合并决定。如有误判请直接回复，下一轮评审会读到。',
    },
}


def run(*args, data=None, env=None):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, input=data, env=env).stdout.decode('utf-8', 'replace')


def git(*args, env=None):
    return run('git', '-c', 'core.quotePath=false', '-c', 'core.symlinks=false', *args, env=env)


def api(path):
    return json.loads(run('gh', 'api', path))


def api_all(path):
    pages = json.loads(run('gh', 'api', '--paginate', '--slurp', path + '?per_page=100'))
    return [item for page in pages for item in page]


def output(**values):
    with open(os.environ.get('GITHUB_OUTPUT', os.devnull), 'a', encoding='utf-8') as f:
        for key, value in values.items():
            f.write(f'{key}={value}\n')


def ours(reviews):
    """The reviews of this script, oldest first. The marker alone proves nothing: anyone can write it."""
    return [r for r in reviews if (r['user'] or {}).get('login') == BOT and MARKER.search(r['body'] or '')]


def skip_reason(pr, own, manual):
    if pr['state'] != 'open': return 'it is not open'
    if manual: return None
    if pr['draft']: return 'it is a draft'
    if (pr['user'] or {}).get('type') == 'Bot': return 'a bot opened it'
    if any(l['name'] == SKIP_LABEL for l in pr['labels']): return f'it has the label {SKIP_LABEL}'
    if any(MARKER.search(r['body'])[1] == pr['head']['sha'] for r in own): return 'this commit has been reviewed'
    if len(own) >= MAX_ROUNDS: return f'it has had {MAX_ROUNDS} reviews; start another by hand'
    return None


def safe_name(path):
    """Where a file of the pull request goes: Claude Code would load these as its own configuration, in any folder."""
    return '/'.join(p + '.from-pr' if CONFIG.fullmatch(p) else p for p in path.split('/'))


def write_tree(commit, out):
    """The files of a commit. core.symlinks=false makes a link a small text file, so that none leads out of the folder."""
    os.makedirs(out, exist_ok=True)
    env = {**os.environ, 'GIT_INDEX_FILE': os.path.abspath(out) + '.index'}
    git('read-tree', commit, env=env)
    git('checkout-index', '--all', '--force', f'--prefix={out}/', env=env)
    os.remove(env['GIT_INDEX_FILE'])
    for folder, folders, files in os.walk(out, topdown=False):
        for name in files + folders:
            path = os.path.join(folder, name)
            if os.path.islink(path): os.remove(path)
            elif safe_name(name) != name: os.rename(path, os.path.join(folder, safe_name(name)))


def said(items, where=lambda i: ''):
    return '\n\n'.join(f"### {(i['user'] or {}).get('login', 'ghost')}, {i.get('created_at') or i.get('submitted_at')}{where(i)}\n\n{i['body']}"
                       for i in items if i['body']) or '(nothing)'


def prepare(out):
    repo, number = os.environ['GITHUB_REPOSITORY'], int(os.environ['PR'])
    pr = api(f'repos/{repo}/pulls/{number}')
    reviews = api_all(f'repos/{repo}/pulls/{number}/reviews')
    own = ours(reviews)
    why = skip_reason(pr, own, os.environ.get('MANUAL') == 'true')
    if why:
        print(f'::notice::No review of #{number}: {why}')
        return output(go='false')

    head = pr['head']['sha']
    git('fetch', '-q', 'origin', f'+refs/pull/{number}/head:refs/review/head')
    base = git('merge-base', f"origin/{pr['base']['ref']}", head).strip()
    diff = ['diff', '--no-ext-diff', '--no-textconv', '--no-color', '--find-renames']
    os.makedirs(out)

    def write(name, text):
        with open(os.path.join(out, name), 'w', encoding='utf-8') as f: f.write(text)

    write('pr.md', '\n\n'.join([
        f"# #{number}: {pr['title']}",
        f"By {(pr['user'] or {}).get('login', 'ghost')}, into `{pr['base']['ref']}`. Merge base {base}, head {head}.",
        '## Description, in the words of the author', pr['body'] or '(empty)',
        '## Commits', git('log', '--reverse', '--format=### %h %s%n%n%b', f'{base}..{head}'),
        '## Changed files (added, removed, name)', git(*diff, '--numstat', base, head)]))
    write('diff.patch', git(*diff, base, head))
    write('discussion.md', '\n\n'.join([
        '## Comments', said(api_all(f'repos/{repo}/issues/{number}/comments')[-40:]),
        '## Reviews', said(reviews[-10:]),
        '## Comments on lines', said(api_all(f'repos/{repo}/pulls/{number}/comments')[-80:], lambda c: f", {c['path']}:{c.get('line') or 'outdated'}")]))
    if own:
        last = MARKER.search(own[-1]['body'])[1]
        try:  # gone after a force push
            git('fetch', '-q', 'origin', last)
            write('since-last-review.patch', git(*diff, last, head))
        except subprocess.CalledProcessError:
            print(f'::notice::The commit of the last review, {last}, is no longer there')
    write_tree(head, os.path.join(out, 'head'))
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'schema.json'), encoding='utf-8') as f:
        schema = json.dumps(json.load(f), separators=(',', ':'))
    if "'" in schema: sys.exit('schema.json: no apostrophes, it is quoted with them')
    output(go='true', head=head, schema=schema)


def commentable(files):
    """The lines GitHub takes a comment on: those in the hunks. A file without a patch (binary, too large) has none."""
    lines = {}
    for f in files:
        sides = lines[f['filename']] = {'LEFT': set(), 'RIGHT': set()}
        for line in (f.get('patch') or '').split('\n'):
            hunk = re.match(r'@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@', line)
            if hunk: old, new = int(hunk[1]), int(hunk[2]); continue
            if line[:1] in (' ', '-'): sides['LEFT'].add(old); old += 1
            if line[:1] in (' ', '+'): sides['RIGHT'].add(new); new += 1
    return lines


def tame(text):
    """The model has read other people's text: no mentions, and no comments that could pass for our marker. Its folder is not the reader's."""
    parts = re.split(r'(```.*?```|`[^`\n]*`)', text, flags=re.S)
    parts[::2] = [re.sub(r'@(?=\w)', '@\u200b', p) for p in parts[::2]]
    return re.sub(r'\breview-input/(head/)?', '', ''.join(parts)).replace('<!--', '&lt;!--').strip()


def verdict(result):
    stages = [result['requirement']['status'], result['approach']['status']]
    code = result['code']
    if 'needs_changes' in stages or any(f['severity'] in SERIOUS for f in code['findings'] + code['still_open']): return 'needs_changes'
    return next((s for s in ('needs_clarification', 'needs_evidence') if s in stages), 'pass')


def place(f):
    return f['path'].removeprefix('./').removeprefix('review-input/').removeprefix('head/')


def identity(f):
    return f['severity'], ' '.join(tame(f['title']).split()), place(f)


def listed(f):
    return '- [{}] {} — `{}:{}`'.format(*identity(f), f['line'])


def split(code, own):
    """The new findings, and one line for each old one: what the model calls still open, and what it has written out once more
    although an earlier review has it (the same file, title and severity; the line may have moved)."""
    known = {m for r in own for m in LISTED.findall(r['body'].replace('\r', ''))} | {identity(f) for f in code['still_open']}
    new, old = [], {}
    for f in sorted(code['still_open'] + code['findings'], key=lambda f: SEVERITIES.index(f['severity'])):
        if identity(f) in known: old.setdefault(identity(f), f)
        else: new.append(f)
    return new, list(old.values())


def render(result, lines, head, own):
    """The body of the review and its comments on lines. own: the earlier reviews."""
    t = TEXT[result['language']]
    findings, old = split(result['code'], own)
    bullets = lambda items: '\n'.join('- ' + tame(i) for i in items)
    counts = [f'{n} {s}' for s in SEVERITIES if (n := sum(f['severity'] == s for f in findings + old))]
    verdict_ = verdict(result)
    parts = [f"**{t['head'][verdict_]}**" + (f" ({', '.join(counts)})" if counts else ''), t['again' if own else 'first']]
    for name in ('requirement', 'approach'):
        stage = result[name]
        parts += [f"**{t[name]} — {t[stage['status']]}**", tame(stage['summary'])]
        for key in ('evidence', 'suggestions'):
            if stage[key]: parts += [f'**{t[key]}**', bullets(stage[key])]
    parts += [f"**{t['code']} — {t[result['code']['status']]}**", tame(result['code']['summary'])]
    comments, outside, small = [], [], []
    for f in findings:
        path = place(f)
        title = f"[{f['severity']}] {tame(f['title'])}"
        body = f"{tame(f['body'])}\n\n**{t['fix']}**\n\n{tame(f['suggestion'])}"
        if f['severity'] not in SERIOUS:
            small.append(f"**{title}** — `{path}:{f['line']}`\n\n{body}")
        elif f['line'] in lines.get(path, {}).get(f['side'], ()):
            comments.append({'path': path, 'line': f['line'], 'side': f['side'], 'body': f'**{title}**\n\n{body}'})
        else:
            outside.append(f"**{title}** — `{path}:{f['line']}`\n\n{body}")
    if findings: parts.append('\n'.join(map(listed, findings)))
    elif result['code']['status'] == 'reviewed' and not old: parts.append(t['none'])
    if outside: parts += [f"**{t['outside']}**", *outside]
    if small: parts += [f"<details><summary>{t['small']}</summary>", *small, '</details>']
    if old: parts += [f"**{t['old']}**", '\n'.join(map(listed, old))]
    if result['questions']: parts += [f"**{t['questions']}**", bullets(result['questions'])]
    parts += [f"**{t['testing']}**", t['notrun']]
    if result['testing']: parts.append(bullets(result['testing']))
    end = f"---\n\n<!-- windroid-review:{head} -->\n*WinDroid Bot — {t['foot']}*"
    return '\n\n'.join(parts)[:60000] + '\n\n' + end, comments


def publish():
    repo, number, head = os.environ['GITHUB_REPOSITORY'], int(os.environ['PR']), os.environ['HEAD_SHA']
    raw = os.environ['RESULT']
    if not raw.strip(): sys.exit('The model gave no answer: see the job "analyze"')
    if SECRET.search(raw): sys.exit('The answer holds something that looks like a key: not published')
    result = json.loads(raw)
    files = api_all(f'repos/{repo}/pulls/{number}/files')
    own = ours(api_all(f'repos/{repo}/pulls/{number}/reviews'))
    body, comments = render(result, commentable(files), head, own)
    if os.environ.get('DRY_RUN') == 'true':
        return print(json.dumps({'body': body, 'comments': comments}, ensure_ascii=False, indent=1))
    pr = api(f'repos/{repo}/pulls/{number}')
    if pr['state'] != 'open' or pr['head']['sha'] != head:
        return print(f'::notice::#{number} was closed or has newer commits: this review is not published')

    def post(**review):
        return json.loads(run('gh', 'api', '-X', 'POST', f'repos/{repo}/pulls/{number}/reviews', '--input', '-',
                              data=json.dumps({'commit_id': head, 'event': 'COMMENT', **review}).encode()))
    try:
        review = post(body=body, comments=comments)
    except subprocess.CalledProcessError:
        if not comments: raise
        print('::warning::GitHub refused the comments on lines: they go into the text of the review')
        review = post(body=render(result, {}, head, own)[0])
    print(f"::notice::{verdict(result)}, {len(comments)} comments on lines: {review['html_url']}")


if __name__ == '__main__':
    if sys.argv[1:2] == ['prepare'] and len(sys.argv) == 3: prepare(sys.argv[2])
    elif sys.argv[1:] == ['publish']: publish()
    else: sys.exit(__doc__)
