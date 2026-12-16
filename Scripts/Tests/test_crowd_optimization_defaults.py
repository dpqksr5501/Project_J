"""Review changes to the shipped crowd profiles alongside the measured baselines."""
import configparser
from pathlib import Path
import unittest


def settings(name):
    # Unreal uses repeated keys for arrays. Only read scalar settings here.
    config = configparser.ConfigParser(strict=False, interpolation=None, delimiters=('=',),
                                       inline_comment_prefixes=(';',))
    with (Path(__file__).resolve().parents[2] / 'Config' / name).open(encoding='utf-8-sig') as stream:
        config.read_file(stream)
    return config


class CrowdOptimizationDefaults(unittest.TestCase):
    def test_runtime_defaults(self):
        game = settings('DefaultEngine.ini')
        server = settings('DedicatedServerEngine.ini')
        for config, role, values in (
            (game, 'game', {'a.Budget.Enabled': 1, 'tick.AllowBatchedTicks': 1,
                            'net.Iris.UseIrisReplication': 1, 'np.ProjectJ.ReplicationBlobDelta': 2,
                            'mover.Prediction.ReuseFlyingParams': 1, 'ProjectJ.Bounds.SharedPhysicsCache': 1}),
            (server, 'server', {'a.Budget.Enabled': 0, 'net.Iris.UseIrisReplication': 1,
                                'Net.IsPushModelEnabled': 1, 'tick.AllowBatchedTicks': 1,
                                'net.iris.AllowParallelNetTick': 1,
                                'net.Iris.MinimumNumberOfFramesBetweenBaselines': 2}),
        ):
            for key, value in values.items():
                with self.subTest(role=role, key=key):
                    self.assertEqual(config.getint('SystemSettings', key), value)
            for key in ('ProjectJ.Net.CombatIrisPrioritizer', 'ProjectJ.Net.EngagementPriority',
                        'ProjectJ.Net.EnableIrisCrowdDensityFilter', 'ProjectJ.Animation.ServerMeleeWindow',
                        'ProjectJ.AnimationBudget.Enabled', 'ProjectJ.AnimationBudget.DenseEvaluationPriority',
                        'ProjectJ.AnimationBudget.CompleteAirPose', 'ProjectJ.PlayerTrajectory.DeferGroundPrediction',
                        'ProjectJ.Mover.PreparedGroundPrediction', 'ProjectJ.Locomotion.ReuseSamples',
                        'ProjectJ.Locomotion.SkipSettledOTMAimSpring', 'ProjectJ.Mover.CacheStrafeRotationCurve'):
                for section in ('SystemSettings', 'ConsoleVariables'):
                    with self.subTest(role=role, section=section, key=key):
                        self.assertEqual(config.getint(section, key, fallback=1), 1)
            for section in ('SystemSettings', 'ConsoleVariables'):
                with self.subTest(role=role, section=section, key='Project_J.Anim.EarlyRenderedLeaders'):
                    self.assertEqual(config.getint(section, 'Project_J.Anim.EarlyRenderedLeaders', fallback=0), 0)
        driver = server['/Script/Project_J.Project_JIpNetDriver']
        for key, expected in (('NetServerMaxTickRate', 30), ('MaxInternetClientRate', 100000),
                              ('MaxClientRate', 100000), ('MaxBattlePlayers', 127)):
            with self.subTest(key=key):
                self.assertEqual(driver.getint(key), expected)

    def test_effects_profiles(self):
        profiles = settings('DefaultScalability.ini')
        game = settings('DefaultEngine.ini')
        # Order is Low, Medium, High, Epic, Cinematic. These are intentionally different.
        for key, values in {
            'ProjectJ.AnimationBudget.CrowdWork': (208, 1023, 471, 471, 0),
            'ProjectJ.AnimationBudget.RemotePosePopulation': (32, 32, 0, 0, 0),
            'ProjectJ.AnimationBudget.RemotePoseHold': (2, 2, 0, 0, 0),
            'ProjectJ.ClothBudget.LocalBaseIterationCap': (4, 0, 0, 0, 0),
            'ProjectJ.ClothBudget.LocalMaxIterations': (6, 10, 0, 0, 0),
            'ProjectJ.ClothBudget.MaxFullRemoteParts': (0, 0, 0, 0, 4),
            'ProjectJ.ClothBudget.PauseOptInRemote': (1, 0, 0, 0, 0),
            'ProjectJ.ClothBudget.ParkRemoteVariants': (1, 1, 1, 1, 0),
            'ProjectJ.Combat.Presentation.OtherPlayerOptionalEffects': (0, 0, 1, 1, 1),
        }.items():
            # A higher-priority global assignment would mask quality changes.
            for section in ('SystemSettings', 'ConsoleVariables'):
                with self.subTest(section=section, key=key):
                    self.assertFalse(game.has_option(section, key))
            for tier, expected in zip(('0', '1', '2', '3', 'Cine'), values, strict=True):
                with self.subTest(tier=tier, key=key):
                    self.assertEqual(profiles.getint('EffectsQuality@' + tier, key), expected)
