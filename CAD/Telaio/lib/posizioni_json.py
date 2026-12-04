"""Scrittura JSON atomica; impedisce di sovrascrivere modifiche esterne al pannello."""
import json
from pathlib import Path
import tempfile


def salva(file, dati, testo_atteso):
    file = Path(file)
    if file.read_text() != testo_atteso:
        raise ValueError('Il file %s e stato modificato fuori dal pannello. Chiudere il pannello e rigenerare il CAD prima di continuare.' % file.name)
    testo = json.dumps(dati, ensure_ascii=False, indent=2, allow_nan=False)+'\n'
    with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=file.parent,
                                     prefix=file.stem+'_', suffix='.tmp', delete=False) as f:
        temporaneo = Path(f.name)
        try:
            f.write(testo)
        except Exception:
            temporaneo.unlink(missing_ok=True)
            raise
    try:
        temporaneo.replace(file)
    finally:
        temporaneo.unlink(missing_ok=True)
    return testo
