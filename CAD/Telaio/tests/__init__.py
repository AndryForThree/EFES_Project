"""Eseguire: python3 -m unittest discover -s CAD/Telaio/tests -t CAD/Telaio."""
from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parent.parent
sys.path[:0]=[str(ROOT/'lib'),str(ROOT/'tests')]
