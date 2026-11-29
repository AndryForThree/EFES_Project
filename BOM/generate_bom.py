"""Synchronize the EFES bill of materials and export DigiKey order quantities."""

import csv
import fcntl
import json
import math
import os
import re
import shutil
import subprocess
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import Path
from tempfile import NamedTemporaryFile, TemporaryDirectory
from xml.etree import ElementTree

HERE = Path(__file__).resolve().parent
MASTER = "Master BOM"
WIRING = "Wiring"
HEADER = ["Part Number", "Description", "Quantity"]
BOARD_HEADER = ["Board", "Quantity"]
MASTER_END = [WIRING, "Total", "Spare", "Stock", "Order Qty"]
PRICE_TIERS = (1, 10, 100)
PRICE_HEADERS = [*(f"Unit Price {tier}+ (EUR)" for tier in PRICE_TIERS), "Order Cost (EUR)"]
MASTER_WIDTHS = [150, 230, 87, 87, 87, 61, 55, 55, 55, 72, 82, 82, 82, 86]
EURO_FORMAT = {"type": "CURRENCY", "pattern": '"€" #,##0.00'}
SCOPE = "https://www.googleapis.com/auth/drive.file"
SPREADSHEET_MIME = "application/vnd.google-apps.spreadsheet"
GENERATED = "#E5E7EB"
EDITABLE = "#D6E9FF"
WARNING = "#FFF2B3"
ERROR = "#F8CACA"
HEADER_COLOR = "#CBD5E1"
SHEET_FILE = re.compile(r'\(property\s+"sheetfile"\s+("(?:\\.|[^"\\])*")|"(?:\\.|[^"\\])*"', re.I)


class BOMError(Exception):
    """A failure that prevents a safe spreadsheet update or CSV export."""


class Log:
    def __init__(self):
        self.errors = 0
        self.warnings = 0

    def write(self, level, message):
        self.errors += level == "ERROR"
        self.warnings += level == "WARNING"
        color = {"INFO": "36", "ERROR": "31", "WARNING": "33"}[level]
        label = f"[{level}]"
        if sys.stdout.isatty():
            label = f"\033[{color}m{label}\033[0m"
        print(f"{label} {message}", flush=True)


@dataclass(frozen=True)
class Part:
    pn: str
    description: str
    quantity: int
    source: str


@dataclass(frozen=True)
class Formula:
    text: str


def load_config(path):
    config = json.loads(path.read_text(encoding="utf-8"))
    name = config["spreadsheet_name"]
    if not isinstance(name, str) or not name.strip():
        raise BOMError("spreadsheet_name must be a non-empty string")
    boards = {}
    for board in config["boards"]:
        title = board["name"]
        directory = Path(board["path"])
        if (not isinstance(title, str) or not title or title != title.strip()
                or len(title) > 100 or re.search(r"[:\\/?*\[\]]", title)
                or title.casefold() in {n.casefold() for n in (*boards, MASTER, *MASTER_END, *PRICE_HEADERS, *HEADER)}):
            raise BOMError(f"Invalid or duplicate board name {title!r}")
        if directory.is_absolute():
            raise BOMError(f"{title} | Board path must be relative to config.json")
        boards[title] = (path.parent / directory).resolve()
    if len(boards) != 3 or len(set(boards.values())) != 3:
        raise BOMError("Configure three distinct PCB project directories")
    return name, boards


def main_schematic(directory):
    projects = sorted(directory.glob("*.kicad_pro"))
    if len(projects) != 1:
        raise BOMError(f"{directory} | Expected one .kicad_pro, found {len(projects)}")
    schematic = projects[0].with_suffix(".kicad_sch")
    if not schematic.is_file():
        raise BOMError(f"{directory} | Main schematic {schematic.name} is missing")
    return schematic


def read_kicad_bom(path, board):
    root = ElementTree.parse(path).getroot()
    components = root.find("components")
    if root.tag != "export" or components is None:
        raise BOMError("Invalid KiCad XML BOM (missing components section)")
    parts = []
    seen = set()
    for component in components.findall("comp"):
        flags = {prop.get("name") for prop in component.findall("property")
                 if prop.get("value") is None}
        if flags & {"dnp", "exclude_from_board"}:
            continue
        ref = component.get("ref", "").strip()
        if not ref or ref.endswith("?") or ref.casefold() in seen:
            raise BOMError(f"Invalid or duplicate physical reference {ref!r} in KiCad export")
        seen.add(ref.casefold())
        source = f"{board}:{ref}"
        fields = {field.get("name"): (field.text or "").strip()
                  for field in component.findall("fields/field")}
        if "exclude_from_bom" not in flags:
            description = component.findtext("description", "").strip()
            parts.append(Part(fields.get("PN", ""), description, 1, source))

        socket_pn, socket_qty, socket_description = (
            fields.get(name, "") for name in ("Socket PN", "Socket Qty", "Socket_Description")
        )
        if any((socket_pn, socket_qty, socket_description)):
            if not socket_pn or not socket_description:
                raise BOMError(f"{source} | Set Socket PN and Socket_Description to add sockets")
            if not re.fullmatch(r"[0-9]+", socket_qty) or int(socket_qty) < 1:
                raise BOMError(f"{source} | Socket Qty must be a positive integer")
            parts.append(Part(socket_pn, socket_description, int(socket_qty), f"{source} (socket)"))
    return parts


def kicad(project, *arguments):
    run = subprocess.run(
        ["kicad-cli", "sch", *arguments], cwd=project, capture_output=True,
        text=True, errors="replace", timeout=90, env={**os.environ, "LC_ALL": "C.UTF-8"},
    )
    messages = "\n".join(filter(None, (run.stdout.strip(), run.stderr.strip())))
    if run.returncode or re.search(r"(?im)\b(?:error:|failed to load|annotation errors)", messages):
        raise BOMError(messages or f"KiCad exited with code {run.returncode}")


def validate_child_sheets(schematic, scratch, seen):
    # KiCad can silently replace a missing or invalid child with an empty sheet.
    # Check Sheetfile references and have KiCad parse each child as a root on a scratch copy.
    for match in SHEET_FILE.finditer(schematic.read_text(encoding="utf-8-sig")):
        filename = match.group(1)
        if filename is None:
            continue
        child = (schematic.parent / json.loads(filename)).resolve()
        if child in seen:
            continue
        seen.add(child)
        if not child.is_file():
            raise BOMError(f"{schematic.name} | Missing child schematic {child}")
        shutil.copyfile(child, scratch)
        try:
            kicad(scratch.parent, "upgrade", str(scratch))
        except BOMError as exc:
            raise BOMError(f"{child} | {exc}") from exc
        validate_child_sheets(child, scratch, seen)


def extract_boards(boards, log):
    result = {}
    with TemporaryDirectory(prefix="efes-bom-") as directory:
        for board, project in boards.items():
            log.write("INFO", f"Extracting BOM from {board}")
            try:
                schematic = main_schematic(project)
                output = Path(directory) / "bom.xml"
                output.unlink(missing_ok=True)
                validate_child_sheets(schematic, Path(directory) / "child.kicad_sch", {schematic})
                kicad(project, "export", "netlist", "--format", "kicadxml", "--output",
                      str(output), str(schematic))
                result[board] = read_kicad_bom(output, board)
            except FileNotFoundError as exc:
                if exc.filename == "kicad-cli":
                    exc = BOMError("kicad-cli is missing. Install KiCad 10 and check PATH")
                log.write("ERROR", f"{board} | {exc}")
                continue
            except (BOMError, OSError, ValueError, subprocess.TimeoutExpired,
                    ElementTree.ParseError) as exc:
                log.write("ERROR", f"{board} | {exc}")
                continue
            log.write("INFO", f"{board} | Extracted {sum(part.quantity for part in result[board])} physical components")
    return result


def atomic_write(path, write):
    temp = None
    try:
        with NamedTemporaryFile(mode="w", encoding="utf-8", newline="",
                                dir=path.parent, prefix=f".{path.name}.", delete=False) as handle:
            temp = Path(handle.name)
            write(handle)
        temp.replace(path)
    finally:
        if temp is not None:
            temp.unlink(missing_ok=True)


def google_services(log):
    from google.auth.exceptions import RefreshError
    from google.auth.transport.requests import Request
    from google.oauth2.credentials import Credentials
    from google_auth_oauthlib.flow import InstalledAppFlow
    from googleapiclient.discovery import build

    token = HERE / "token.json"
    credentials_file = HERE / "credentials.json"
    credentials = None
    if token.exists():
        try:
            credentials = Credentials.from_authorized_user_file(str(token), [SCOPE])
        except (ValueError, TypeError):
            log.write("INFO", "Cached Google credentials are unreadable. Starting authorization.")

    if credentials and not credentials.valid and credentials.refresh_token:
        try:
            credentials.refresh(Request())
        except RefreshError as exc:
            if exc.retryable:
                raise BOMError("Google could not refresh the token. Try again.") from None
            credentials = None
            log.write("INFO", "Google authorization expired or was revoked.")

    if not credentials or not credentials.valid:
        if not credentials_file.is_file():
            raise BOMError(f"Missing OAuth desktop credentials at {credentials_file}")
        log.write("INFO", "Complete Google authorization in the browser.")
        try:
            flow = InstalledAppFlow.from_client_secrets_file(str(credentials_file), [SCOPE])
            credentials = flow.run_local_server(
                host="127.0.0.1", port=0, timeout_seconds=180, prompt="consent",
                authorization_prompt_message="",
            )
        except Exception as exc:
            raise BOMError(f"Google authorization failed ({type(exc).__name__}). "
                           "Check the browser, test user and desktop client setup.") from None

    atomic_write(token, lambda handle: handle.write(credentials.to_json()))
    drive = build("drive", "v3", credentials=credentials)
    sheets = build("sheets", "v4", credentials=credentials).spreadsheets()
    return drive, sheets


def find_spreadsheet(drive, name):
    escaped = name.replace("\\", "\\\\").replace("'", "\\'")
    query = f"name = '{escaped}' and trashed = false and mimeType = '{SPREADSHEET_MIME}'"
    files = drive.files()
    matches = []
    page = None
    while True:
        response = files.list(
            q=query, pageToken=page, supportsAllDrives=True, includeItemsFromAllDrives=True,
            fields="nextPageToken,incompleteSearch,files(id,name)",
        ).execute()
        if response.get("incompleteSearch"):
            raise BOMError("Google Drive returned incomplete search results")
        matches.extend(item["id"] for item in response.get("files", []) if item["name"] == name)
        page = response.get("nextPageToken")
        if not page:
            break
    if len(matches) > 1:
        raise BOMError(f"Multiple accessible Google spreadsheets are named {name!r}")
    return matches[0] if matches else None


def raw_sheet_rows(sheets, spreadsheet_id, titles):
    if not titles:
        return {}
    ranges = ["'" + title.replace("'", "''") + ("'!A:N" if title == MASTER else "'!A:C")
              for title in titles]
    data = sheets.get(
        spreadsheetId=spreadsheet_id, ranges=ranges,
        fields="sheets(properties(title),data(rowData(values(userEnteredValue))))",
    ).execute()
    rows_by_title = {}
    for sheet in data.get("sheets", []):
        grid = (sheet.get("data") or [{}])[0]
        rows = [
            [value.get("userEnteredValue", {}) for value in row.get("values", [])]
            for row in grid.get("rowData", [])
        ]
        while rows and not any(rows[-1]):
            rows.pop()
        rows_by_title[sheet["properties"]["title"]] = rows
    if rows_by_title.keys() != set(titles):
        raise BOMError("Google Sheets did not return all requested tabs")
    return rows_by_title


def entered(row, column):
    return row[column] if column < len(row) else {}


def text_value(cell):
    return cell.get("stringValue", "").strip()


def read_master(rows):
    if not any(any(row) for row in rows):
        return {}, {}
    if len(rows) < 6 or [text_value(entered(rows[0], i)) for i in range(2)] != BOARD_HEADER:
        raise BOMError(f"{MASTER} | Missing Board and Quantity headers in A1:B1")
    header = [text_value(entered(rows[5], i)) for i in range(14)]
    price_headers = header[10:]
    if (header[:2] != HEADER[:2] or header[5:10] != MASTER_END
            or (any(price_headers) and price_headers != PRICE_HEADERS)):
        raise BOMError(f"{MASTER} | Unexpected consolidated table header in row 6")
    if not any(price_headers) and any(any(row[10:14]) for row in rows):
        raise BOMError(f"{MASTER} | Columns K:N must be empty before adding prices")

    board_quantities = {}
    for row_num, row in enumerate(rows[1:4], 2):
        board = text_value(entered(row, 0))
        if not board or board in board_quantities:
            raise BOMError(f"{MASTER} row {row_num} | Missing or duplicate board name {board!r}")
        board_quantities[board] = entered(row, 1)

    adjustments = {}
    for row_num, row in enumerate(rows[6:], 7):
        if not any(row):
            continue
        pn = text_value(entered(row, 0))
        if not pn:
            raise BOMError(f"{MASTER} row {row_num} | Missing or invalid Part Number")
        if pn in adjustments:
            raise BOMError(f"{MASTER} row {row_num} | Duplicate Part Number {pn!r}")
        adjustments[pn] = tuple(entered(row, i) for i in (7, 8, 10, 11, 12))
    return board_quantities, adjustments


def integer(cell, location, log, minimum=0):
    number = cell.get("numberValue")
    if (type(number) in (int, float) and math.isfinite(number)
            and number == int(number) and (minimum is None or number >= minimum)):
        return int(number)
    expected = "an integer" if minimum is None else "a non-negative integer"
    log.write("ERROR", f"{location} | Expected {expected}")
    return None


def read_wiring(rows, log):
    has_header = bool(rows and any(rows[0]))
    if has_header and [text_value(entered(rows[0], i)) for i in range(3)] != HEADER:
        raise BOMError(f"{WIRING} | Unexpected header in A1:C1")

    parts = []
    errors = set()
    for row_num, row in enumerate(rows[1:], 2):
        if not any(row):
            continue
        source = f"{WIRING} row {row_num}"
        pn_cell, desc_cell, qty_cell = (entered(row, i) for i in range(3))
        pn = text_value(pn_cell)
        if not pn:
            log.write("ERROR", f"{source} | Missing or invalid Part Number (enter plain text)")
        valid_description = not desc_cell or "stringValue" in desc_cell
        if not valid_description:
            log.write("ERROR", f"{source} | Description must be plain text")
        quantity = integer(qty_cell, f"{source} | Quantity", log)
        if not pn or not valid_description or quantity is None:
            errors.add(row_num)
        if pn:
            parts.append(Part(pn, text_value(desc_cell), quantity or 0, source))
    return has_header, parts, errors


def description_key(description):
    return not description, description.casefold(), description


def descriptions(parts, log):
    sources = defaultdict(lambda: defaultdict(list))
    for part in parts:
        if part.pn:
            sources[part.pn][part.description].append(part.source)
    chosen = {}
    warnings = {}
    for pn, options in sorted(sources.items()):
        chosen[pn] = min(options, key=description_key)
        if len(options) > 1:
            details = "\n".join(f"{', '.join(sorted(refs))} → {desc or '(blank)'}"
                                for desc, refs in sorted(options.items()))
            warnings[pn] = f"Description mismatch for {pn}\n{details}"
            log.write("WARNING", warnings[pn])
    return chosen, warnings


def rgb(hex_color):
    return {channel: int(hex_color[offset:offset + 2], 16) / 255
            for channel, offset in zip(("red", "green", "blue"), (1, 3, 5))}


def cell_format(color, *, header=False, numeric=False, plain_text=False, border=True):
    line = {"style": "SOLID", "color": rgb("#000000")}
    result = {
        "backgroundColor": rgb(color),
        "textFormat": {"fontFamily": "Arial", "fontSize": 10, "bold": header},
        "horizontalAlignment": "RIGHT" if numeric and not header else "LEFT",
        "verticalAlignment": "MIDDLE",
        "wrapStrategy": "WRAP",
    }
    if border:
        result["borders"] = {side: line for side in ("top", "bottom", "left", "right")}
    if plain_text:
        result["numberFormat"] = {"type": "TEXT"}
    return result


def cell(value, color=GENERATED, *, header=False, numeric=False, note=None, border=True, currency=False):
    data = {"userEnteredFormat": cell_format(color, header=header, numeric=numeric, border=border)}
    if currency:
        data["userEnteredFormat"]["numberFormat"] = EURO_FORMAT
    if isinstance(value, dict):
        if value:
            data["userEnteredValue"] = value
    elif isinstance(value, Formula):
        data["userEnteredValue"] = {"formulaValue": value.text}
    elif isinstance(value, int):
        data["userEnteredValue"] = {"numberValue": value}
    elif value:
        data["userEnteredValue"] = {"stringValue": value}
    if note:
        data["note"] = note
    return data


def head(labels):
    return [cell(label, HEADER_COLOR, header=True) for label in labels]


def board_table(parts, warnings):
    counts = Counter()
    options = defaultdict(set)
    for part in parts:
        if part.pn:
            counts[part.pn] += part.quantity
            options[part.pn].add(part.description)
    rows = [head(HEADER)]
    for pn, quantity in sorted(counts.items()):
        desc = min(options[pn], key=description_key)
        note = warnings.get(pn)
        rows.append([
            cell(pn), cell(desc, WARNING if note else GENERATED, note=note),
            cell(quantity, numeric=True),
        ])
    for part in parts:
        if not part.pn:
            rows.append([
                cell("", ERROR, note=f"{part.source} | Missing Part Number"),
                cell(f"{part.description} [{part.source.split(':', 1)[1]}]".strip(), ERROR),
                cell(part.quantity, ERROR, numeric=True),
            ])
    return rows, counts


def valid_number_formula(reference, nonnegative):
    terms = [f"ISNUMBER({reference})", f"MOD({reference},1)=0"]
    if nonnegative:
        terms.append(f"{reference}>=0")
    return ",".join(terms)


def order_cost_formula(row):
    qty = f"J{row}"
    prices = [f"{column}{row}" for column in "KLM"]
    cost = '""'
    for tier, price in zip(PRICE_TIERS, prices):
        valid_price = f"AND(ISNUMBER({price}),{price}>=0,NOT(ISFORMULA({price})))"
        cost = f'IF({qty}>={tier},IF({valid_price},ROUND({qty}*{price},2),""),{cost})'
    return Formula(f'=IFERROR(IF({qty}=0,0,{cost}),"")')


def master_table(board_counts, wiring, chosen, warnings, previous_quantities, previous_parts, log):
    rows = [head(BOARD_HEADER)]
    quantities = {}
    for board in board_counts:
        index = len(rows) + 1
        value = previous_quantities.get(board, {"numberValue": 1})
        quantity = integer(value, f"{MASTER} | {board} assembly quantity (B{index})", log)
        quantities[board] = quantity
        rows.append([cell(board), cell(value, EDITABLE if quantity is not None else ERROR, numeric=True)])
    rows[1].extend([{}, *(
        cell(label, color, border=False) for label, color in
        [("Generated", GENERATED), ("Manual input", EDITABLE), ("Warning", WARNING), ("Error", ERROR)]
    )])
    last_row = max(7, len(chosen) + 6)
    rows[2].extend([{}, cell("Priced subtotal", HEADER_COLOR, header=True),
                    cell(Formula(f"=SUM(N7:N{last_row})"), numeric=True, currency=True)])
    rows[3].extend([{}, cell("Lines to price", HEADER_COLOR, header=True),
                    cell(Formula(f'=COUNTIFS(J7:J{last_row},">0",N7:N{last_row},"")'), numeric=True)])
    rows.extend([[], head([*HEADER[:2], *board_counts, *MASTER_END, *PRICE_HEADERS])])

    export = []
    for pn, description in chosen.items():
        index = len(rows) + 1
        spare_cell, stock_cell, *price_cells = previous_parts.get(
            pn, ({"numberValue": 0}, {"numberValue": 0}, {}, {}, {}),
        )
        spare = integer(spare_cell, f"{MASTER} | {pn} Spare (H{index})", log, minimum=None)
        stock = integer(stock_cell, f"{MASTER} | {pn} Stock (I{index})", log)
        note = warnings.get(pn)
        row = [cell(pn), cell(description, WARNING if note else GENERATED, note=note)]
        for board_index, counts in enumerate(board_counts.values(), 2):
            reference = f"$B${board_index}"
            check = valid_number_formula(reference, True)
            row.append(cell(Formula(f"=IF(AND({check}),{counts[pn]}*{reference},NA())"), numeric=True))
        check = ",".join((valid_number_formula(f"H{index}", False),
                          valid_number_formula(f"I{index}", True)))
        row.extend([
            cell(wiring[pn], numeric=True),
            cell(Formula(f"=SUM(C{index}:F{index})"), numeric=True),
            cell(spare_cell, ERROR if spare is None else EDITABLE, numeric=True),
            cell(stock_cell, ERROR if stock is None else EDITABLE, numeric=True),
            cell(Formula(f"=IF(AND({check}),MAX(0,G{index}+H{index}-I{index}),NA())"), numeric=True),
        ])
        for column, price_cell in zip("KLM", price_cells):
            price = price_cell.get("numberValue")
            invalid = price_cell and (type(price) not in (int, float) or not math.isfinite(price) or price < 0)
            note = "Enter a non-negative unit price in EUR. Leave blank if unknown."
            if invalid:
                log.write("WARNING", f"{MASTER} | {pn} Unit Price ({column}{index}) | {note}")
            row.append(cell(price_cell, WARNING if invalid else EDITABLE, numeric=True,
                            currency=True, note=note if invalid else None))
        row.append(cell(order_cost_formula(index), numeric=True, currency=True))
        rows.append(row)

        if spare is not None and stock is not None and None not in quantities.values():
            total = wiring[pn] + sum(counts[pn] * quantities[board]
                                    for board, counts in board_counts.items())
            order = max(0, total + spare - stock)
            if order:
                export.append((pn, order))
    return rows, export


def grid_range(sheet_id, row_start, row_end, col_start, col_end):
    return {"sheetId": sheet_id, "startRowIndex": row_start, "endRowIndex": row_end,
            "startColumnIndex": col_start, "endColumnIndex": col_end}


def column_width_requests(sheet_id, widths):
    return [
        {"updateDimensionProperties": {
            "range": {"sheetId": sheet_id, "dimension": "COLUMNS",
                      "startIndex": index, "endIndex": index + 1},
            "properties": {"pixelSize": width},
            "fields": "pixelSize",
        }}
        for index, width in enumerate(widths)
    ]


def layout(sheet, header_row, row_count, widths):
    sheet_id = sheet["sheetId"]
    grid = sheet.get("gridProperties", {})
    properties = {
        "rowCount": max(grid.get("rowCount", 1000), row_count),
        "columnCount": max(grid.get("columnCount", 26), len(widths)),
        "frozenRowCount": header_row,
    }
    requests = [
        {"updateSheetProperties": {
            "properties": {"sheetId": sheet_id, "gridProperties": properties},
            "fields": "gridProperties(rowCount,columnCount,frozenRowCount)",
        }},
        {"setBasicFilter": {"filter": {
            "range": grid_range(sheet_id, header_row - 1, row_count, 0, len(widths)),
        }}},
    ]
    return requests + column_width_requests(sheet_id, widths)


def write_table(sheet, rows, widths, header_row=1):
    sheet_id = sheet["sheetId"]
    requests = layout(sheet, header_row, len(rows), widths)
    # An open-ended row range clears stale generated rows, notes and highlighting.
    requests.append({"updateCells": {
        "range": {"sheetId": sheet_id, "startColumnIndex": 0, "endColumnIndex": len(widths)},
        "rows": [{"values": row} for row in rows],
        "fields": "userEnteredValue,userEnteredFormat,note",
    }})
    return requests


def format_wiring(sheet, rows, has_header, errors, warnings, old_end):
    sheet_id = sheet["sheetId"]
    row_count = max(1, len(rows))
    requests = layout(sheet, 1, row_count, [200, 380, 100])
    if not has_header:
        requests.append({"updateCells": {
            "start": {"sheetId": sheet_id, "rowIndex": 0, "columnIndex": 0},
            "rows": [{"values": head(HEADER)}],
            "fields": "userEnteredValue",
        }})
    formats = [{"values": [cell("", HEADER_COLOR, header=True) for _ in HEADER]}]
    for index, row in enumerate(rows[1:], 2):
        row_formats = []
        for column in range(3):
            color = EDITABLE
            if index in errors:
                color = ERROR
            elif column == 1 and text_value(entered(row, 0)) in warnings:
                color = WARNING
            row_formats.append({"userEnteredFormat": cell_format(
                color, numeric=column == 2, plain_text=column < 2, border=any(row),
            )})
        formats.append({"values": row_formats})
    # Format one entry row below the data so numeric-looking PNs are entered as text.
    formats.append({"values": [{"userEnteredFormat": cell_format(
        EDITABLE, numeric=column == 2, plain_text=column < 2, border=False,
    )} for column in range(3)]})
    required_rows = max(old_end + 1, len(formats))
    requests[0]["updateSheetProperties"]["properties"]["gridProperties"]["rowCount"] = max(
        sheet.get("gridProperties", {}).get("rowCount", 1000), required_rows,
    )
    requests.append({"updateCells": {
        "range": grid_range(sheet_id, 0, required_rows, 0, 3),
        "rows": formats,
        "fields": "userEnteredFormat",
    }})
    return requests


def plan_update(metadata, existing, boards, log):
    sheets = {sheet["properties"]["title"]: sheet["properties"] for sheet in metadata}
    previous_quantities, previous_parts = read_master(existing.get(MASTER, []))
    wiring_rows = existing.get(WIRING, [])
    has_header, wiring_parts, errors = read_wiring(wiring_rows, log)
    chosen, warnings = descriptions(
        [part for parts in boards.values() for part in parts] + wiring_parts, log,
    )
    wiring = Counter()
    for part in wiring_parts:
        wiring[part.pn] += part.quantity

    requests = []
    next_id = max((sheet["sheetId"] for sheet in sheets.values()), default=-1) + 1
    old_boards = iter(sorted((previous_quantities.keys() - boards.keys()) & sheets.keys()))
    for title in [MASTER, *boards, WIRING]:
        if title in sheets:
            continue
        old = next(old_boards, None) if title in boards else None
        if old:
            sheets[title] = {**sheets[old], "title": title}
            requests.append({"updateSheetProperties": {
                "properties": {"sheetId": sheets[old]["sheetId"], "title": title},
                "fields": "title",
            }})
        else:
            sheets[title] = {"title": title, "sheetId": next_id}
            requests.append({"addSheet": {"properties": sheets[title]}})
            next_id += 1

    board_counts = {}
    for title, parts in boards.items():
        rows, board_counts[title] = board_table(parts, warnings)
        requests.extend(write_table(sheets[title], rows, [200, 380, 100]))
    rows, export = master_table(board_counts, wiring, chosen, warnings,
                                previous_quantities, previous_parts, log)
    requests.extend(write_table(sheets[MASTER], rows, MASTER_WIDTHS, 6))
    old_end = next((sheet.get("basicFilter", {}).get("range", {}).get("endRowIndex", 0)
                    for sheet in metadata if sheet["properties"]["title"] == WIRING), 0)
    requests.extend(format_wiring(sheets[WIRING], wiring_rows, has_header, errors, warnings, old_end))
    return requests, export, len(chosen)


def sync(drive, sheets, name, boards, log):
    spreadsheet_id = find_spreadsheet(drive, name)
    created = not spreadsheet_id
    if created:
        file = drive.files().create(
            body={"name": name, "mimeType": SPREADSHEET_MIME}, fields="id",
        ).execute()
        spreadsheet_id = file["id"]
        log.write("INFO", "Created Google spreadsheet")

    document = sheets.get(
        spreadsheetId=spreadsheet_id, fields="spreadsheetUrl,sheets(properties,basicFilter)",
    ).execute()
    metadata = document["sheets"]
    titles = [sheet["properties"]["title"] for sheet in metadata]
    setup = []
    if len(titles) == 1 and titles[0] not in {MASTER, WIRING, *boards}:
        title = "'" + titles[0].replace("'", "''") + "'"
        if created or not sheets.values().get(
            spreadsheetId=spreadsheet_id, range=title, valueRenderOption="FORMULA",
        ).execute().get("values"):
            # Reuse the initial blank tab, including after an interrupted first run.
            properties = metadata[0]["properties"]
            properties["title"] = MASTER
            setup = [
                {"updateSheetProperties": {
                    "properties": {"sheetId": properties["sheetId"], "title": MASTER}, "fields": "title",
                }},
                {"updateSpreadsheetProperties": {"properties": {"locale": "en_US"}, "fields": "locale"}},
            ]
    existing = raw_sheet_rows(sheets, spreadsheet_id, [title for title in titles if title in (MASTER, WIRING)])
    requests, export, count = plan_update(metadata, existing, boards, log)
    sheets.batchUpdate(spreadsheetId=spreadsheet_id, body={"requests": setup + requests}).execute()
    log.write("INFO", f"Google Sheets updated | {count} unique part numbers")
    if not log.errors and count:
        verify_orders(sheets, spreadsheet_id, count, export)
    return document["spreadsheetUrl"], export


def verify_orders(sheets, spreadsheet_id, count, expected):
    rows = sheets.values().get(
        spreadsheetId=spreadsheet_id, range=f"'{MASTER}'!A7:J{count + 6}",
        valueRenderOption="UNFORMATTED_VALUE",
    ).execute().get("values", [])
    actual = []
    for row_num, row in enumerate(rows, 7):
        if len(row) != 10 or type(row[9]) not in (int, float) or row[9] < 0:
            raise BOMError(f"{MASTER} | Invalid calculated Order Qty in J{row_num}")
        if row[9]:
            actual.append((row[0], row[9]))
    if len(rows) != count or sorted(actual) != expected:
        raise BOMError(f"{MASTER} | Calculated orders changed during synchronization. Run again.")


def write_csv(path, export):
    def write(handle):
        writer = csv.writer(handle)
        writer.writerow(["Part Number", "Quantity"])
        writer.writerows(export)

    atomic_write(path, write)


def google_failure(exc):
    status = getattr(getattr(exc, "resp", None), "status", None)
    if status is None:
        return type(exc).__name__
    details = [f"HTTP {status}"]
    try:
        error = json.loads(exc.content)["error"]
        for item in error.get("details", []) + error.get("errors", []):
            for value in (item.get("reason"), item.get("metadata", {}).get("service")):
                if value and re.fullmatch(r"[\w.-]+", value) and value not in details:
                    details.append(value)
    except (AttributeError, ValueError, KeyError, TypeError):
        content_type = exc.resp.get("content-type", "").split(";", 1)[0]
        if content_type != "application/json":
            details.append(f"unexpected response type {content_type or 'unknown'}")
    return ", ".join(details)


def run():
    log = Log()
    csv_path = HERE / "DigiKey_BOM.csv"
    try:
        csv_path.unlink(missing_ok=True)
        name, board_paths = load_config(HERE / "config.json")
        boards = extract_boards(board_paths, log)
        if len(boards) == len(board_paths):
            for parts in boards.values():
                for part in parts:
                    if not part.pn:
                        log.write("ERROR", f"{part.source} | Missing Part Number")
            drive, sheets = google_services(log)
            url, export = sync(drive, sheets, name, boards, log)
            print(url)
            if not log.errors:
                write_csv(csv_path, export)
                log.write("INFO", f"Wrote {len(export)} order lines to {csv_path.name}")
    except ImportError:
        log.write("ERROR", "Install the Python dependencies from requirements.txt")
    except (BOMError, OSError, ValueError, KeyError, TypeError) as exc:
        log.write("ERROR", str(exc))
    except Exception as exc:
        # OAuth and HTTP exceptions may include request data. Report status without dumping it.
        log.write("ERROR", f"Google operation failed ({google_failure(exc)})")
    print(f"Warnings: {log.warnings} | Errors: {log.errors}")
    if log.errors:
        print("DigiKey export blocked")
    return int(bool(log.errors))


def main():
    with Path(__file__).open("rb") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print("[ERROR] A BOM generation is already running in this checkout", file=sys.stderr)
            return 1
        try:
            return run()
        except KeyboardInterrupt:
            print("\n[ERROR] Interrupted | DigiKey export blocked", file=sys.stderr)
            return 1


if __name__ == "__main__":
    sys.exit(main())
