import csv
import io
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

import generate_bom as bom


def text(value):
    return {"stringValue": value}


def number(value):
    return {"numberValue": value}


def entered_rows(update):
    return [
        [cell.get("userEnteredValue", {}) for cell in row["values"]]
        for row in update["rows"]
    ]


class BOMTests(unittest.TestCase):
    def setUp(self):
        self.log = bom.Log()
        self.output = redirect_stdout(io.StringIO())
        self.output.__enter__()
        self.addCleanup(self.output.__exit__, None, None, None)
        self.boards = {
            "One": [bom.Part("PN-1", "Resistor", 1, "One:R1"),
                    bom.Part("PN-2", "Capacitor", 1, "One:C1"),
                    bom.Part("PN-3", "Diode", 1, "One:D1")],
            "Two": [bom.Part("PN-1", "10k resistor", 1, "Two:R2")],
            "Three": [],
        }
        self.metadata = [{"properties": {"title": name, "sheetId": i}}
                         for i, name in enumerate([bom.MASTER, *self.boards, bom.WIRING])]
        self.wiring_rows = [[text(value) for value in bom.HEADER],
                            [text("PN-1"), text("Resistor"), number(3)],
                            [text("WIRE"), text("Cable"), number(2)]]

    def table(self, requests, sheet_id):
        return next(request["updateCells"] for request in requests if "updateCells" in request
                    and request["updateCells"].get("range", {}).get("sheetId") == sheet_id)

    def test_initial_creation_and_exact_name_reuse(self):
        drive, sheets = Mock(), Mock()
        files = drive.files.return_value
        files.list.return_value.execute.side_effect = [
            {"files": []}, {"files": [{"id": "id", "name": "Master"}]},
        ]
        files.create.return_value.execute.return_value = {"id": "id"}
        sheets.get.return_value.execute.side_effect = [
            {"spreadsheetUrl": "url", "sheets": [{"properties": {"title": "Sheet1", "sheetId": 0}}]},
            {"spreadsheetUrl": "url", "sheets": self.metadata},
            {"sheets": [self.metadata[0], self.metadata[-1]]},
        ]
        sheets.values.return_value.get.return_value.execute.return_value = {
            "values": [[pn, "", 0, 0, 0, 0, 0, 0, 0, quantity]
                       for pn, quantity in [("PN-1", 2), ("PN-2", 1), ("PN-3", 1)]]
        }
        first = bom.sync(drive, sheets, "Master", self.boards, self.log)
        second = bom.sync(drive, sheets, "Master", self.boards, self.log)
        self.assertEqual(first, ("url", [("PN-1", 2), ("PN-2", 1), ("PN-3", 1)]))
        self.assertEqual(second, first)
        files.create.assert_called_once_with(body={"name": "Master", "mimeType": bom.SPREADSHEET_MIME}, fields="id")
        self.assertEqual(sheets.batchUpdate.call_count, 2)
        initial = sheets.batchUpdate.call_args_list[0].kwargs["body"]["requests"]
        self.assertEqual(initial[0]["updateSheetProperties"]["properties"]["title"], bom.MASTER)
        self.assertEqual([request["addSheet"]["properties"]["title"]
                          for request in initial if "addSheet" in request],
                         ["One", "Two", "Three", bom.WIRING])

    def test_regeneration_preserves_by_key_and_forgets_removed_parts(self):
        requests, _, _ = bom.plan_update(self.metadata, {}, self.boards, self.log)
        master = entered_rows(self.table(requests, 0))
        master[6][7:9] = [number(-2), number(1)]
        master[7][7:9] = [number(5), number(4)]
        master[6][10:13] = [number(0.132), number(0.119), number(0.09)]
        master[7][10] = number(2.50)
        master[1][1], master[2][1] = number(4), number(0)
        master[6], master[7] = master[7], master[6]
        self.boards["One"][1] = bom.Part("NEW", "Connector", 1, "One:J1")
        self.boards["One"].append(bom.Part("PN-1", "Resistor", 1, "One:R3"))
        self.boards = {name: self.boards[name] for name in ("Two", "One", "Three")}
        requests, export, _ = bom.plan_update(
            self.metadata, {bom.MASTER: master, bom.WIRING: self.wiring_rows}, self.boards, self.log,
        )
        self.assertEqual(export, [("NEW", 4), ("PN-1", 8), ("PN-3", 4), ("WIRE", 2)])
        self.assertEqual(self.table(requests, 4)["fields"], "userEnteredFormat")
        updated = entered_rows(self.table(requests, 0))
        quantities, parts = bom.read_master(updated)
        self.assertEqual(quantities, {"Two": number(0), "One": number(4), "Three": number(1)})
        self.assertEqual(parts["PN-1"], (number(-2), number(1), number(0.132), number(0.119), number(0.09)))
        self.assertNotIn("PN-2", parts)
        self.assertEqual(updated[7][3]["formulaValue"], "=IF(AND(ISNUMBER($B$3),MOD($B$3,1)=0,$B$3>=0),2*$B$3,NA())")
        self.boards["One"].append(bom.Part("PN-2", "Capacitor", 1, "One:C1"))
        requests, export, _ = bom.plan_update(
            self.metadata, {bom.MASTER: updated, bom.WIRING: self.wiring_rows}, self.boards, self.log,
        )
        self.assertIn(("PN-2", 4), export)
        self.assertEqual(bom.read_master(entered_rows(self.table(requests, 0)))[1]["PN-2"],
                         (number(0), number(0), {}, {}, {}))
        with TemporaryDirectory() as directory:
            path = Path(directory) / "DigiKey_BOM.csv"
            bom.write_csv(path, export)
            with path.open(newline="") as handle:
                self.assertEqual(list(csv.reader(handle)), [
                    ["Part Number", "Quantity"], ["NEW", "4"], ["PN-1", "8"],
                    ["PN-2", "4"], ["PN-3", "4"], ["WIRE", "2"],
                ])

    def test_legacy_master_gains_tier_prices_with_live_cost_formulas(self):
        requests, _, _ = bom.plan_update(self.metadata, {}, self.boards, self.log)
        legacy_rows = [row[:10] for row in entered_rows(self.table(requests, 0))]
        requests, export, _ = bom.plan_update(self.metadata, {bom.MASTER: legacy_rows}, self.boards, self.log)
        rows = entered_rows(self.table(requests, 0))
        self.assertEqual(rows[5][10:], [text(label) for label in bom.PRICE_HEADERS])
        self.assertEqual(rows[6][10:13], [{}, {}, {}])
        self.assertEqual(rows[2][4], {"formulaValue": "=SUM(N7:N9)"})
        self.assertEqual(rows[3][4], {"formulaValue": '=COUNTIFS(J7:J9,">0",N7:N9,"")'})
        formula = rows[6][13]["formulaValue"]
        self.assertLess(formula.index("J7>=100"), formula.index("J7>=10,"))
        for price, tier in zip("KLM", (1, 10, 100)):
            self.assertIn(f'IF(J7>={tier},IF(AND(ISNUMBER({price}7),{price}7>=0,NOT(ISFORMULA({price}7))),ROUND(J7*{price}7,2),"")', formula)
        self.assertEqual(export, [("PN-1", 2), ("PN-2", 1), ("PN-3", 1)])
        self.assertEqual(self.log.errors, 0)

    def test_component_diagnostics_and_invalid_manual_quantities(self):
        self.boards["One"].append(bom.Part("", "Connector", 1, "One:J1"))
        self.wiring_rows[2][2] = number(-1)
        requests, _, _ = bom.plan_update(
            self.metadata, {bom.WIRING: self.wiring_rows}, self.boards, self.log,
        )
        issue = self.table(requests, 1)["rows"][-1]["values"]
        mismatch = self.table(requests, 0)["rows"][6]["values"][1]
        wiring = self.table(requests, 4)["rows"][2]["values"][2]
        self.assertIn("One:J1", issue[0]["note"])
        self.assertEqual(issue[0]["userEnteredFormat"]["backgroundColor"], bom.rgb(bom.ERROR))
        self.assertEqual(wiring["userEnteredFormat"]["backgroundColor"], bom.rgb(bom.ERROR))
        self.assertEqual(mismatch["userEnteredFormat"]["backgroundColor"], bom.rgb(bom.WARNING))
        self.assertEqual(self.log.warnings, 1)
        self.assertEqual(self.log.errors, 1)

        self.boards["Two"][0] = bom.Part("PN-1", "Resistor", 1, "Two:R2")
        self.boards["One"].pop()
        self.wiring_rows[2][2] = number(1)
        requests, _, _ = bom.plan_update(
            self.metadata, {bom.WIRING: self.wiring_rows}, self.boards, self.log,
        )
        description = self.table(requests, 0)["rows"][6]["values"][1]
        wiring = self.table(requests, 4)["rows"][2]["values"][2]
        self.assertEqual(description["userEnteredFormat"]["backgroundColor"], bom.rgb(bom.GENERATED))
        self.assertEqual(wiring["userEnteredFormat"]["backgroundColor"], bom.rgb(bom.EDITABLE))

    def test_kicad_xml_filters_excluded_parts(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "bom.xml"
            path.write_text('''<export><components>
                <comp ref="U1"><description>Logic IC</description>
                    <fields><field name="PN"> 1234 </field></fields></comp>
                <comp ref="R1"><property name="dnp"/></comp>
                <comp ref="R2"><property name="exclude_from_bom"/></comp>
                <comp ref="J1"><property name="exclude_from_board"/></comp>
                <comp ref="R3"/>
                </components></export>''')
            self.assertEqual(bom.read_kicad_bom(path, "One"), [
                bom.Part("1234", "Logic IC", 1, "One:U1"),
                bom.Part("", "", 1, "One:R3"),
            ])

    def test_socket_fields_add_parts_with_their_own_quantities(self):
        fields = '''<fields>
            <field name="PN">MODULE</field>
            <field name="Socket PN">00123</field>
            <field name="Socket Qty">2</field>
            <field name="Socket_Description">Pin Socket 2.54mm, 02x12</field>
        </fields>'''
        export = f'''<export><components>
            <comp ref="U1">{fields}</comp>
            <comp ref="U2"><property name="exclude_from_bom"/>{fields}</comp>
            <comp ref="U3"><property name="dnp"/>{fields}</comp>
        </components></export>'''
        with TemporaryDirectory() as directory:
            path = Path(directory) / "bom.xml"
            path.write_text(export)
            parts = bom.read_kicad_bom(path, "One")
            rows, counts = bom.board_table(parts, {})
            self.assertEqual(counts, {"00123": 4, "MODULE": 1})
            self.assertEqual(rows[1][1]["userEnteredValue"], text("Pin Socket 2.54mm, 02x12"))
            self.assertEqual(parts[-1].source, "One:U2 (socket)")
            requests, _, _ = bom.plan_update(self.metadata, {}, {**self.boards, "One": parts}, self.log)
            previous = entered_rows(self.table(requests, 0))
            previous[1][1] = number(3)
            _, orders, _ = bom.plan_update(self.metadata, {bom.MASTER: previous},
                                           {**self.boards, "One": parts}, self.log)
            self.assertIn(("00123", 12), orders)
            for invalid in ("", "0", "1.5"):
                path.write_text(export.replace('name="Socket Qty">2', f'name="Socket Qty">{invalid}'))
                with self.assertRaisesRegex(bom.BOMError, "One:U1 .* Socket Qty"):
                    bom.read_kicad_bom(path, "One")

    def test_duplicate_master_rows_and_spreadsheets_are_rejected(self):
        requests, _, _ = bom.plan_update(self.metadata, {}, self.boards, self.log)
        master = entered_rows(self.table(requests, 0))
        master.append(master[-1])
        with self.assertRaisesRegex(bom.BOMError, "Duplicate Part Number"):
            bom.plan_update(self.metadata, {bom.MASTER: master}, self.boards, self.log)
        drive = Mock()
        drive.files.return_value.list.return_value.execute.side_effect = [
            {"files": [{"id": "1", "name": "Master"}], "nextPageToken": "next"},
            {"files": [{"id": "2", "name": "Master"}]},
        ]
        with self.assertRaisesRegex(bom.BOMError, "Multiple accessible"):
            bom.find_spreadsheet(drive, "Master")

    def test_extraction_failure_leaves_sheets_untouched_and_invalidates_csv(self):
        with TemporaryDirectory() as directory:
            scratch = Path(directory)
            csv_path = scratch / "DigiKey_BOM.csv"
            csv_path.write_text("stale")
            with (patch.object(bom, "HERE", scratch),
                  patch.object(bom, "load_config", return_value=("Name", self.boards)),
                  patch.object(bom, "main_schematic", side_effect=bom.BOMError("Missing schematic")),
                  patch.object(bom, "google_services") as google):
                self.assertEqual(bom.run(), 1)
                google.assert_not_called()
            self.assertFalse(csv_path.exists())

    def test_missing_pn_updates_sheets_and_blocks_csv(self):
        self.boards["One"].append(bom.Part("", "Connector", 1, "One:J1"))
        with TemporaryDirectory() as directory:
            scratch = Path(directory)
            with (patch.object(bom, "HERE", scratch),
                  patch.object(bom, "load_config", return_value=("Name", self.boards)),
                  patch.object(bom, "extract_boards", return_value=self.boards),
                  patch.object(bom, "google_services", return_value=(Mock(), Mock())),
                  patch.object(bom, "sync", return_value=("url", [("PN-1", 2)])) as sync):
                self.assertEqual(bom.run(), 1)
                sync.assert_called_once()
            self.assertFalse((scratch / "DigiKey_BOM.csv").exists())

    def test_failed_sheets_update_invalidates_csv(self):
        with TemporaryDirectory() as directory:
            scratch = Path(directory)
            path = scratch / "DigiKey_BOM.csv"
            path.write_text("stale")
            with (patch.object(bom, "HERE", scratch),
                  patch.object(bom, "load_config", return_value=("Name", self.boards)),
                  patch.object(bom, "extract_boards", return_value=self.boards),
                  patch.object(bom, "google_services", return_value=(Mock(), Mock())),
                  patch.object(bom, "sync", side_effect=RuntimeError("API rejected update"))):
                self.assertEqual(bom.run(), 1)
            self.assertFalse(path.exists())

    def test_csv_is_blocked_when_sheet_formula_results_disagree(self):
        sheets = Mock()
        formula_rows = [["PN-1", "", 0, 0, 0, 0, 0, 0, 0, "#ERROR!"]]
        sheets.values.return_value.get.return_value.execute.return_value = {"values": formula_rows}
        with self.assertRaisesRegex(bom.BOMError, "Invalid calculated Order Qty in J7"):
            bom.verify_orders(sheets, "id", 1, [("PN-1", 2)])
        formula_rows[0][9] = 3
        with self.assertRaisesRegex(bom.BOMError, "Calculated orders changed"):
            bom.verify_orders(sheets, "id", 1, [("PN-1", 2)])

    def test_reads_manually_entered_cells_and_ignores_format_only_rows(self):
        sheets = Mock()
        sheets.get.return_value.execute.return_value = {"sheets": [{
            "properties": {"title": bom.WIRING},
            "data": [{"rowData": [
                {"values": [{"userEnteredValue": text("001")}, {}, {"userEnteredValue": number(2)}]},
                {"values": [{}, {}, {}]},
            ]}],
        }]}
        self.assertEqual(bom.raw_sheet_rows(sheets, "id", [bom.WIRING]), {
            bom.WIRING: [[text("001"), {}, number(2)]],
        })
        fields = sheets.get.call_args.kwargs["fields"]
        self.assertEqual(fields.count("("), fields.count(")"))


if __name__ == "__main__":
    unittest.main()
