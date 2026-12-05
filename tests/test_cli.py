import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = os.environ.get('IMPACT_MAP_BIN', str(ROOT / 'impact-map'))
EXAMPLE = ROOT / 'examples' / 'manifest.tsv'


class ImpactTests(unittest.TestCase):
    def run_cli(self, changes, *, manifest=EXAMPLE, change_file='-', machine=True):
        argv = [BINARY, '--manifest', str(manifest), '--changes', str(change_file)]
        if machine:
            argv.append('--json')
        return subprocess.run(argv, input=changes, text=True, capture_output=True, check=False)

    def report(self, changes, **kwargs):
        process = self.run_cli(changes, **kwargs)
        self.assertEqual(process.returncode, 0, process.stderr)
        return json.loads(process.stdout)

    def custom(self, manifest, changes):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / 'manifest.tsv'
            path.write_text(manifest, encoding='utf-8')
            return self.run_cli(changes, manifest=path)

    def test_transitive_consumers_and_deduplicated_checks(self):
        result = self.report(None, change_file=ROOT / 'examples' / 'contracts-change.txt')
        self.assertEqual(result['mode'], 'selective')
        self.assertEqual(result['checks'], ['contract:test', 'frontend:lint', 'inventory:test',
                                            'native:test', 'web:test'])
        packages = {p['name']: p for p in result['packages']}
        self.assertEqual(set(packages), {'schemas', 'inventory', 'web', 'native'})
        self.assertEqual(packages['web']['chain'], ['schemas', 'inventory', 'web'])
        self.assertEqual(packages['web']['changed_path'], 'libs/contracts/order.schema.json')

    def test_nested_and_adjacent_ownership(self):
        result = self.report('apps/store/native/test.cpp\napps/storefront/test.ts\n')
        self.assertEqual([p['name'] for p in result['packages']], ['native', 'studio'])
        result = self.report('apps/store/native\n')
        self.assertEqual([p['name'] for p in result['packages']], ['native'])
        result = self.report('apps/store/natively.ts\n')
        self.assertEqual([p['name'] for p in result['packages']], ['web'])

    def test_global_rules_explain_full_fallback(self):
        result = self.report('pnpm-lock.yaml\n.github/workflows/build.yml\n')
        self.assertEqual(result['mode'], 'full')
        self.assertEqual(result['fallback'], [
            {'path': '.github/workflows/build.yml', 'reason': 'global directory'},
            {'path': 'pnpm-lock.yaml', 'reason': 'global file'},
        ])
        self.assertEqual(len(result['packages']), 6)
        self.assertEqual(len(result['checks']), 7)
        self.assertEqual(result['packages'][0]['chain'], [])

    def test_unowned_path_fails_safe_including_prefix_collision(self):
        result = self.report('apps/storefront2/a.ts\npnpm-lock.yaml.bak\n.github/workflows-old/check.yml\n')
        self.assertEqual(result['mode'], 'full')
        self.assertTrue(all(x['reason'] == 'unowned path' for x in result['fallback']))

    def test_empty_change_list(self):
        self.assertEqual(self.report('\n'), {'mode': 'selective', 'fallback': [],
                                              'packages': [], 'checks': []})

    def test_cycle_terminates_and_shortest_explanation_wins(self):
        manifest = ('package\ta\tp/a\npackage\tb\tp/b\npackage\tc\tp/c\n'
                    'check\ta\tunit\ncheck\tb\tunit\ncheck\tc\tunit\n'
                    'depends\tb\ta\ndepends\tc\tb\ndepends\ta\tc\ndepends\tc\ta\n')
        process = self.custom(manifest, 'p/a/changed.c\n')
        self.assertEqual(process.returncode, 0, process.stderr)
        result = json.loads(process.stdout)
        self.assertEqual(result['checks'], ['unit'])
        self.assertEqual(result['packages'][2]['chain'], ['a', 'c'])

    def test_unsafe_or_ambiguous_paths_rejected(self):
        for path in ('/apps/store/index.ts', 'apps/store/../native.ts', 'apps//store/test.ts', 'C:\\apps\\store\\index.ts'):
            with self.subTest(path=path):
                process = self.run_cli(path + '\n')
                self.assertEqual(process.returncode, 2)
                self.assertEqual(process.stdout, '')
                self.assertIn('invalid repo-relative path', process.stderr)

    def test_bad_manifest_never_emits_empty_or_partial_plan(self):
        base = 'package\tx\tp/x\ncheck\tx\tunit\n'
        for invalid_line, message in [
            ('depends\tx\ty\n', 'unknown dependency'),
            ('package\ty\tp/x\n', 'duplicate directory'),
            ('package\ty\tp/y\n', 'package has no checks'),
        ]:
            with self.subTest(message=message):
                process = self.custom(base + invalid_line, 'p/x/test.ts\n')
                self.assertEqual(process.returncode, 2)
                self.assertEqual(process.stdout, '')
                self.assertIn(message, process.stderr)

    def test_quote_in_path_is_valid_json(self):
        result = self.report('apps/store/file "one".ts\n')
        self.assertEqual(result['packages'][0]['changed_path'], 'apps/store/file "one".ts')

    def test_text_demo(self):
        process = self.run_cli('libs/contracts/order.schema.json\n', machine=False)
        self.assertEqual(process.returncode, 0, process.stderr)
        self.assertIn('Selective checks: 4 packages, 5 checks', process.stdout)
        self.assertIn('schemas -> inventory -> web', process.stdout)


if __name__ == '__main__':
    unittest.main()
