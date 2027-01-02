#!/usr/bin/env python3
"""Tests of review.py, without GitHub and without a model: python3 .github/review/test_review.py"""
import copy, os, subprocess, sys, tempfile, unittest
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import review

HEAD, OLD = 'a' * 40, 'b' * 40
PASS = {
    'language': 'en',
    'requirement': {'status': 'pass', 'summary': 'Needed.', 'evidence': ['a.c:1'], 'suggestions': []},
    'approach': {'status': 'pass', 'summary': 'Right.', 'evidence': ['a.c:2'], 'suggestions': []},
    'code': {'status': 'reviewed', 'summary': 'Read.', 'findings': [], 'still_open': []},
    'questions': [], 'testing': [],
}
FILES = [{'filename': 'kernel/a.c', 'patch': '@@ -10,3 +10,4 @@ int f()\n one\n-two\n+TWO\n+more\n three\n\\ No newline at end of file'},
         {'filename': 'big.bin'}]


def finding(**changes):
    return {'severity': 'Major', 'title': 'T', 'body': 'B', 'suggestion': 'S', 'path': 'kernel/a.c', 'line': 11, 'side': 'RIGHT', **changes}


def answer(*findings, **changes):
    result = {**copy.deepcopy(PASS), **changes}
    result['code']['findings'] = list(findings)
    return result


def pull(**changes):
    return {'state': 'open', 'draft': False, 'user': {'login': 'x', 'type': 'User'}, 'labels': [], 'head': {'sha': HEAD}, **changes}


def own(sha, login=review.BOT):
    return {'user': {'login': login}, 'body': f'text\n<!-- windroid-review:{sha} -->'}


class Due(unittest.TestCase):
    def test_reasons(self):
        self.assertIsNone(review.skip_reason(pull(), [], False))
        self.assertIsNone(review.skip_reason(pull(), [own(OLD)], False))
        for pr, reviews in ((pull(state='closed'), []), (pull(draft=True), []), (pull(user={'type': 'Bot'}), []),
                            (pull(labels=[{'name': 'skip-review'}]), []), (pull(), [own(HEAD)]), (pull(), [own(OLD)] * review.MAX_ROUNDS)):
            self.assertTrue(review.skip_reason(pr, reviews, False))

    def test_by_hand(self):
        self.assertIsNone(review.skip_reason(pull(draft=True), [own(HEAD)] * 20, True))
        self.assertTrue(review.skip_reason(pull(state='closed'), [], True))

    def test_marker_of_somebody_else(self):
        self.assertEqual(review.ours([own(HEAD, 'mallory'), {'user': None, 'body': None}, {'user': {'login': review.BOT}, 'body': 'other'}]), [])


class Tree(unittest.TestCase):
    def test_nothing_leads_out_or_configures(self):
        with tempfile.TemporaryDirectory() as folder:
            before = os.getcwd()
            os.chdir(folder)
            try:
                git = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a], check=True, capture_output=True)
                git('init', '-q')
                for name in ('CLAUDE.md', 'sub/claude.md', 'AGENTS.md', '.claude/settings.json', 'sub/.mcp.json', 'kernel/a.c', '.gitattributes'):
                    os.makedirs(os.path.dirname(name) or '.', exist_ok=True)
                    with open(name, 'w') as f: f.write('kernel/a.c export-ignore\n')
                os.symlink('/etc/passwd', 'link')
                os.symlink('/etc', 'dir')
                git('add', '-A'); git('commit', '-qm', 'x')
                review.write_tree('HEAD', 'out/head')
                found = {os.path.relpath(os.path.join(d, f), 'out/head') for d, _, files in os.walk('out/head') for f in files}
                self.assertEqual(found, {'CLAUDE.md.from-pr', 'sub/claude.md.from-pr', 'AGENTS.md.from-pr', '.claude.from-pr/settings.json',
                                         'sub/.mcp.json.from-pr', 'kernel/a.c', '.gitattributes', 'link', 'dir'})
                self.assertFalse(any(os.path.islink(os.path.join('out/head', f)) for f in found))
                with open('out/head/link') as f: self.assertEqual(f.read(), '/etc/passwd')
                self.assertEqual(os.listdir('out'), ['head'])
            finally:
                os.chdir(before)


class Publish(unittest.TestCase):
    def test_lines(self):
        lines = review.commentable(FILES)
        self.assertEqual(lines['kernel/a.c'], {'LEFT': {10, 11, 12}, 'RIGHT': {10, 11, 12, 13}})
        self.assertEqual(lines['big.bin'], {'LEFT': set(), 'RIGHT': set()})

    def test_findings(self):
        body, comments = review.render(answer(finding(severity='Minor', title='small'), finding(path='review-input/head/kernel/a.c', title='large'),
                                              finding(line=99, title='far'), finding(path='big.bin', line=1, title='binary')),
                                       review.commentable(FILES), HEAD, [])
        self.assertEqual([(c['path'], c['line'], c['side']) for c in comments], [('kernel/a.c', 11, 'RIGHT')])
        self.assertIn('[Major] large', comments[0]['body'])
        self.assertTrue(body.startswith('**⚠️ Needs changes** (3 Major, 1 Minor)'))
        self.assertIn('Findings outside the changed lines', body)
        self.assertEqual(review.MARKER.findall(body), [HEAD])

    def test_small_findings_are_in_the_text_only(self):
        body, comments = review.render(answer(finding(severity='Minor', title='small', body='why'), finding(severity='Nit', title='tiny')),
                                       review.commentable(FILES), HEAD, [])
        self.assertEqual(comments, [])
        self.assertIn('- [Minor] small — `kernel/a.c:11`\n- [Nit] tiny — `kernel/a.c:11`', body)
        self.assertRegex(body, r'(?s)<details>.*\*\*\[Minor\] small\*\*.*why.*\[Nit\] tiny.*</details>')
        self.assertNotIn('outside the changed lines', body)

    def test_old_findings_take_one_line(self):
        lines = review.commentable(FILES)
        text = lambda *findings: review.render(answer(*findings), lines, HEAD, [])[0]
        first = {**own(OLD), 'body': text(finding(title='a `x`  @b'), finding(severity='Minor', title='small')).replace('\n', '\r\n')}
        # Written out again although it is known: one line, also where it has moved. More serious than before, or another file: new
        again = answer(finding(title='a `x` @b', line=12, body='LONG'), finding(title='small', body='WORSE'),
                       finding(severity='Minor', title='small', path='other.c', body='OTHER'))
        body, comments = review.render(again, lines, HEAD, [first])
        self.assertEqual([c['body'].split('\n')[0] for c in comments], ['**[Major] small**'])
        self.assertNotIn('LONG', body)
        self.assertIn('OTHER', body)
        self.assertIn('**Still open from earlier reviews, unchanged**\n\n- [Major] a `x` @\u200bb — `kernel/a.c:12`\n\n', body)
        self.assertIn('(2 Major, 1 Minor)', body)
        # What the model calls still open, also when it is in both lists; the round after knows it from there
        same = {k: v for k, v in finding(title='t').items() if k in ('severity', 'title', 'path', 'line')}
        again = answer(finding(title='t', body='LONG')); again['code']['still_open'] = [same]
        body, comments = review.render(again, lines, HEAD, [own(OLD)])
        self.assertEqual((comments, body.count('[Major] t'), 'LONG' in body), ([], 1, False))
        self.assertEqual(review.render(answer(finding(title='t')), lines, HEAD, [{**own(OLD), 'body': body}])[1], [])
        again['code']['findings'] = []
        self.assertEqual(review.verdict(again), 'needs_changes')
        self.assertNotIn('No reportable', review.render(again, lines, HEAD, [own(OLD)])[0])

    def test_verdict(self):
        stage = lambda name, status: {name: {**PASS[name], 'status': status}}
        self.assertEqual(review.verdict(answer()), 'pass')
        self.assertEqual(review.verdict(answer(finding(severity='Minor'))), 'pass')
        self.assertEqual(review.verdict(answer(finding(severity='Blocker'))), 'needs_changes')
        self.assertEqual(review.verdict(answer(**stage('approach', 'needs_evidence'))), 'needs_evidence')
        self.assertEqual(review.verdict(answer(finding(), **stage('approach', 'needs_evidence'))), 'needs_changes')
        self.assertEqual(review.verdict(answer(**stage('requirement', 'needs_clarification'))), 'needs_clarification')

    def test_every_status_has_a_text(self):
        for language in ('en', 'zh'):
            for status in ('pass', 'needs_changes', 'needs_clarification', 'needs_evidence', 'not_reviewed'):
                result = answer(language=language, approach={**PASS['approach'], 'status': status})
                self.assertIn('WinDroid Bot', review.render(result, {}, HEAD, [own(OLD)])[0])

    def test_text_of_strangers(self):
        self.assertEqual(review.tame(f'@everyone <!-- windroid-review:{OLD} --> `@Override`'),
                         f'@\u200beveryone &lt;!-- windroid-review:{OLD} --> `@Override`')
        self.assertEqual(review.tame('`review-input/head/kernel/a.c:3`, review-input/pr.md'), '`kernel/a.c:3`, pr.md')
        body, _ = review.render(answer(testing=['x' * 90000]), {}, HEAD, [])
        self.assertLess(len(body), 65536)
        self.assertEqual(review.MARKER.findall(body), [HEAD])
        for key in ('sk-ant-oat01-abcdefgh', 'ghs_' + 'x' * 36, 'github_pat_' + 'x' * 30):
            self.assertTrue(review.SECRET.search(f'here: {key}.'))


if __name__ == '__main__':
    unittest.main()
