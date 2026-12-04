import unittest
from distanziali_schede import scegli


class SceltaDistanziali(unittest.TestCase):
    def test_scorta_reale_e_spessori(self):
        scorta={6:10,8:10,10:10,12:10}
        self.assertEqual(scegli(8,scorta),(8,0))
        self.assertEqual(scegli(12,scorta),(12,0))
        self.assertEqual(scegli(11,scorta),(10,1))
        h,s=scegli(12.8,scorta)
        self.assertEqual(h,12);self.assertAlmostEqual(s,.8)
        for h in (5,15):
            with self.assertRaises(ValueError): scegli(h,scorta)

    def test_due_viti_non_si_toccano_nei_distanziali(self):
        from distanziali_schede import viti_ff
        for corpo,sotto in ((8,3.5),(10,2.5),(12,3.5),(12,4.3)):
            a,b=viti_ff(corpo,2.1,sotto)
            self.assertGreaterEqual(a-2.1,2.5)
            self.assertGreaterEqual(b-sotto,2.5)
            self.assertLessEqual(a-2.1+b-sotto,corpo-.5)
        with self.assertRaises(ValueError): viti_ff(6,2.1,3.5)
