"""Copy generated files into an optional report directory."""

from pathlib import Path
from shutil import copy2


def copy_report_outputs(files, report_output_dir):
    """Keep the original filenames when copying files for the report."""
    if report_output_dir is None:
        return
    directory = Path(report_output_dir)
    directory.mkdir(parents=True, exist_ok=True)
    for path in files:
        destination = directory / path.name
        if path.resolve() != destination.resolve():
            copy2(path, destination)
