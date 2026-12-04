"""Regressione sui percorsi dopo la separazione macro/lib/config."""
import ast
import importlib.util
from pathlib import Path
import sys
import types
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parent.parent


class Organizzazione(unittest.TestCase):
    def test_radice_solo_macro(self):
        files=[f for f in ROOT.iterdir() if f.is_file()]
        self.assertTrue(files)
        self.assertTrue(all(f.suffix=='.FCMacro' for f in files))
        self.assertFalse(ROOT.with_name('Telaio_Modulare').exists())

    def test_percorsi_import_macro_esistono(self):
        for f in ROOT.rglob('*.FCMacro'):
            if 'cache' in f.parts: continue
            ns=dict(CARTELLA=f.parent,Path=Path,__file__=str(f))
            for n in ast.walk(ast.parse(f.read_text())):
                if (isinstance(n,ast.Call) and isinstance(n.func,ast.Attribute)
                        and n.func.attr=='spec_from_file_location' and len(n.args)>1):
                    if any(isinstance(v,ast.Name) and v.id=='nome' for v in ast.walk(n.args[1])): continue
                    p=eval(compile(ast.Expression(n.args[1]),str(f),'eval'),ns)
                    self.assertTrue(Path(p).is_file(),str(p))

    def test_moduli_caricabili_dopo_spostamento(self):
        app=types.ModuleType('FreeCAD');app.Vector=lambda *a:object()
        widgets=types.ModuleType('QtWidgets');widgets.QDockWidget=object
        pyside=types.ModuleType('PySide');pyside.QtWidgets=widgets;pyside.QtCore=types.ModuleType('QtCore')
        mocks=dict(FreeCAD=app,FreeCADGui=types.ModuleType('FreeCADGui'),
                   Part=types.ModuleType('Part'),ImportGui=types.ModuleType('ImportGui'),PySide=pyside)
        with patch.dict(sys.modules,mocks):
            for f in (ROOT/'lib').glob('*.py'):
                spec=importlib.util.spec_from_file_location('verifica_'+f.stem,f)
                m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)

    def test_libreria_condivisa_dagli_studi_motore(self):
        for f in (ROOT.parent/'Gruppo_Motore/gruppo_motore.py',ROOT.parent/'Supporto_Motore/motore_slitta.py'):
            testo=f.read_text()
            self.assertIn('Telaio/lib/libreria_pezzi.py',testo)
            self.assertNotIn('Telaio_Modulare',testo)
