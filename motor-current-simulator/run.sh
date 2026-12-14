#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"

# Reuse the simulator environment when this folder has no venv yet
PYTHON=.venv/bin/python
if [[ ! -x "$PYTHON" ]]; then
    PYTHON=../steering-simulator/.venv/bin/python
fi
if [[ ! -x "$PYTHON" ]]; then
    echo "Crea prima l'ambiente: python3 -m venv .venv && .venv/bin/python -m pip install -r requirements.txt" >&2
    exit 1
fi

# Decline the first-run email prompt so startup asks no questions
if [[ ! -f "$HOME/.streamlit/credentials.toml" ]]; then
    mkdir -p "$HOME/.streamlit"
    printf '[general]\nemail = ""\n' > "$HOME/.streamlit/credentials.toml"
fi

# Use PORT when given, otherwise the first free port from 8501 upwards
if [[ -n "${PORT:-}" ]]; then
    CHOSEN=$PORT
else
    CHOSEN=$("$PYTHON" - <<'PY'
import socket
for port in range(8501, 8600):
    with socket.socket() as probe:
        try:
            probe.bind(("127.0.0.1", port))
        except OSError:
            continue
        print(port)
        break
PY
)
fi
if [[ -z "$CHOSEN" ]]; then
    echo "Nessuna porta libera tra 8501 e 8599" >&2
    exit 1
fi

URL="http://127.0.0.1:${CHOSEN}"
echo "Aliasing Explorer su ${URL}"

"$PYTHON" -m streamlit run app.py --server.port "$CHOSEN" --server.headless true "$@" &
SERVER=$!
trap 'kill "$SERVER" 2>/dev/null || true' EXIT INT TERM

# Open the browser once the server answers, so the tab is not blank
for _ in $(seq 1 40); do
    if curl -sf "${URL}/_stcore/health" >/dev/null 2>&1; then
        break
    fi
    sleep 0.25
done
if command -v xdg-open >/dev/null 2>&1; then
    xdg-open "$URL" >/dev/null 2>&1 || echo "Apri $URL nel browser"
elif command -v open >/dev/null 2>&1; then
    open "$URL" >/dev/null 2>&1 || echo "Apri $URL nel browser"
else
    echo "Apri $URL nel browser"
fi

wait "$SERVER"
