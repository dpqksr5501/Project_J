import runpy
import unittest
from pathlib import Path

report = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'Validation' / 'Compare-MixedClient.py'))
comparable = report['comparable']


class MixedPairTests(unittest.TestCase):
    def setUp(self):
        self.axis = 'renderedBoundsReuse'
        self.cases = [dict(run=str(i), port=18000+i, renderedBoundsReuse=mode,
                           sourceProvenance=dict(binaries=['project']), renderedEffectsQuality=3)
                      for i, mode in enumerate((1, 0, 0, 1))]

    def test_counterbalanced(self):
        self.assertEqual(comparable(self.cases, self.axis), (1, 0))

    def test_engagement_requires_matching_owner_placement(self):
        cases = [dict(case, renderedBoundsReuse=1, serverEngagementPriority=case[self.axis],
                      renderedCloseOwners=True) for case in self.cases]
        self.assertEqual(comparable(cases, 'serverEngagementPriority'), (1, 0))
        cases[-1]['renderedCloseOwners'] = False
        with self.assertRaises(ValueError):
            comparable(cases, 'serverEngagementPriority')

    def test_skeletal_support_requires_unambiguous_startup_reply(self):
        verify = report['verify_skeletal_support']
        off = '[time][0]r.RayTracing.Geometry.SupportSkeletalMeshes = "0" LastSetBy: SystemSettingsIni'
        on = off.replace('"0"', '"1"')
        self.assertEqual(verify([off], 0), 0)
        self.assertEqual(verify([on], 1), 1)
        for lines in ([], [off, on], [on], ['Cmd: ' + off], [off.replace('Support', '')],
                      [off.replace('SystemSettingsIni', 'Console')]):
            with self.assertRaises(ValueError):
                verify(lines, 0)

    def test_translate_limit_requires_effective_settings_and_unchanged_visibility(self):
        verify = report['verify_translation']
        keys = {'r.RHICmd.ParallelTranslate.Enable':'true', 'r.RHICmd.ParallelTranslate.BatchSubmissions':'false',
                'r.NumBufferedOcclusionQueries':'1', 'r.AllowOcclusionQueries':'true', 'r.HZBOcclusion':'0',
                'r.RDG.ParallelExecute':'2', 'rhi.UseSubmissionThread':'2'}
        common = [f'[time][0]{k} = "{v}" LastSetBy: Constructor' for k,v in keys.items()]
        baseline = '[time][0]r.RHICmd.ParallelTranslate.MaxCommandsPerTranslate = "256" LastSetBy: Constructor'
        limit = baseline.replace('256','64').replace('Constructor','Console')
        self.assertEqual(verify(common+[baseline], 'Baseline'), 256)
        self.assertEqual(verify(common+[limit], '64'), 64)
        hzb = [r for r in common if 'HZBOcclusion' not in r]+['[time][0]r.HZBOcclusion = "1" LastSetBy: Console']
        self.assertEqual(verify(hzb+[baseline], 'Baseline', 'HZB'), 256)
        for rows, variant in ((hzb+[limit], '64'), (common+[baseline], 'Baseline')):
            with self.assertRaises(ValueError):
                verify(rows, variant, 'HZB')
        for rows in (common, common+[baseline], common+[limit,baseline], common+['Cmd: '+limit],
                     common+[limit, common[2].replace('"1"','"2"')]):
            with self.assertRaises(ValueError):
                verify(rows, '64')

    def test_combination_requires_both_measured_settings_and_no_other_changes(self):
        variants = [('Engine', 1), ('Normal', 2)]
        cases = [dict(row, renderedBoundsReuse=1, renderedEvaluationPriority=p, renderedGroundPrediction=g)
                 for row, (p, g) in zip(self.cases, variants + variants[::-1])]
        self.assertEqual(comparable(cases, report['COMBINED']), tuple(variants))
        with self.assertRaises(ValueError):
            comparable(cases, 'renderedGroundPrediction')
        for override in (dict(renderedGroundPrediction=1), dict(renderedBoundsReuse=0)):
            with self.assertRaises(ValueError):
                comparable([cases[0], dict(cases[1], **override), *cases[2:]], report['COMBINED'])

    def test_priority_log(self):
        verify = report['verify_priority']
        engine = 'TaskGraph.TaskPriorities.ParallelAnimationEvaluationTask = "hnn" LastSetBy: Constructor'
        normal = 'TaskGraph.TaskPriorities.ParallelAnimationEvaluationTask = "nnh" LastSetBy: Console'
        verify([engine], 'Engine')
        verify([normal], 'Normal')
        start = 'DenseEvaluationPriority active=1 value=nnh'
        stop = 'DenseEvaluationPriority active=0 value=hnn'
        verify([engine, start, stop, start, stop], 'Dense')
        for rows in ([engine], [engine, start], [engine, stop, start], [engine, start, stop.replace('hnn', 'nnh')]):
            with self.assertRaises(ValueError):
                verify(rows, 'Dense')
        with self.assertRaises(ValueError):
            verify([engine, start, stop], 'Engine')
        for rows in ([], [engine], [normal, engine], [normal.replace('Console', 'Constructor')]):
            with self.assertRaises(ValueError):
                verify(rows, 'Normal')

    def test_effective_ground_policy(self):
        read = report['effective_ground_policy']
        project = 'ProjectJ.Mover.PreparedGroundPrediction = "2" LastSetBy: SystemSettingsIni'
        override = 'ProjectJ.Mover.PreparedGroundPrediction = "1" LastSetBy: Console'
        self.assertEqual(read([project], -1), 2)
        self.assertEqual(read([override], 1), 1)
        for lines, request in (([], -1), ([project, override], -1), ([override], -1), ([override], 2)):
            with self.assertRaises(ValueError):
                read(lines, request)

    def test_order(self):
        with self.assertRaises(ValueError):
            comparable(self.cases[:2], self.axis)
        with self.assertRaises(ValueError):
            comparable([self.cases[i] for i in (0, 1, 3, 2)], self.axis)
        with self.assertRaises(ValueError):
            comparable(self.cases[:3], self.axis)

    def test_change_and_duplication(self):
        for extra in (dict(renderedEffectsQuality=2), dict(run='0'), dict(renderedBoundsReuse=2),
                      dict(sourceProvenance=dict(binaries=['rebuild'])), dict(extra=False)):
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                comparable([*self.cases[:-1], dict(self.cases[-1], **extra)], self.axis)
