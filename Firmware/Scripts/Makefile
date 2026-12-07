PY ?= $(if $(wildcard SymbolsGeneration/.venv/bin/python),$(abspath SymbolsGeneration/.venv/bin/python),python3)
export PYTHONDONTWRITEBYTECODE = 1

.PHONY: all check
all:
	$(PY) prepare_assets.py
check:
	$(PY) -m unittest -v test_flash_manager
	$(PY) -m unittest -v test_prepare_assets
	$(PY) -m unittest discover -s SymbolsGeneration -v
	$(PY) -m unittest discover -s AudioGeneration -v
