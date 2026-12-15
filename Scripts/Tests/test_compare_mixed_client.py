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
