# EFES BOM generator

## Setup on Ubuntu

Install [KiCad 10 for Ubuntu](https://www.kicad.org/download/details/ubuntu/) and check that `kicad-cli version` works. The saved project schematics use the KiCad 10 file format.

From the repository root:

```bash
sudo apt install python3-venv
cd BOM
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install -r requirements.txt
```

Place your Google Desktop OAuth client file at `BOM/credentials.json`. The client needs the Sheets and Drive APIs enabled. With the consent screen in Testing mode, sign in as an approved test user.

`config.json` contains the exact spreadsheet title and three boards, each with a tab name and a project directory relative to the config file. Each directory must have one `.kicad_pro` with a matching root `.kicad_sch`. The configured roots and child sheets are:

| Board | Child sheets |
| --- | --- |
| PCB_HumanSide | LEDs |
| PCB_RoadSide | Motor_Driver → DRV8874_DevBoard |
| PCB_Sensor | ADC_Conditioning |

## Run

In `BOM/` with the virtual environment active:

```bash
python3 generate_bom.py
```

Save the KiCad schematics before each run. The tool reads `PN` and `Description` from KiCad's XML netlist. It skips DNP symbols and symbols excluded from the PCB. A symbol excluded from the BOM can still supply a separate socket entry.

### Dev board sockets

On a dev board symbol, set `Socket PN` to the socket part number, `Socket Qty` to the positive integer number of sockets per module, and `Socket_Description` to a description such as `Pin Socket 2.54mm, 01x06`. The generator adds the socket as its own component and groups it with other entries using the same PN. Leave all three fields blank for a module without sockets. If a module is DNP or excluded from the PCB, its sockets are skipped too.

The first run opens a browser for Google consent and creates the configured spreadsheet if needed. Later runs reuse and refresh `token.json`. If Google rejects the refresh token, the browser reopens for consent. Renewals are expected while the app is in Testing mode. Both OAuth files are local and ignored by Git.

## Edit the spreadsheet

- In **Master BOM**, set board assembly quantities in **B2:B4** and edit **Spare** and **Stock** in the consolidated table. Assembly quantities and stock are non-negative integers. Spare is a signed integer. The formulas recalculate immediately when these cells change.
- Enter the supplier's EUR **unit prices** at the **1+**, **10+**, and **100+** quantity breaks in columns **K:M**. Use a decimal point for the sheet's US locale. The applicable tier is based on **Order Qty**. For example, 9 units use the 1+ price and 10 units use the 10+ price. Adjust **Spare** to compare order quantities. Prices are preserved by PN on regeneration.
- EUR cells display two decimal places. **Order Cost** multiplies the order quantity by the full entered unit price and rounds to cents. Leave unknown prices blank. **Priced subtotal** sums the priced lines. **Lines to price** counts positive order quantities with a missing or invalid price at their tier. Enter the supplier's component prices on a consistent tax basis. The subtotal covers components and excludes separate shipping or fees.
- In **Wiring**, enter part numbers, descriptions and total quantities in **A2:C**. Enter part numbers as plain text and quantities as non-negative integers. Apply plain-text formatting before bulk-pasting numeric-looking part numbers, especially those with leading zeros. Regenerate to incorporate wiring changes into Master BOM.
- Blue cells are editable. Grey cells are generated. Yellow descriptions indicate conflicting descriptions for a PN. The consolidated table uses the first nonblank description in alphabetical order. Red rows or cells flag errors. Missing PCB PNs show the component reference in the corresponding board row.
- Regenerate after editing the inputs or saving schematic changes. This refreshes `DigiKey_BOM.csv` with only positive order quantities. Validation or synchronization errors remove the previous CSV. Removed PNs lose their adjustments and prices. If they return, adjustments start at zero and prices are blank.

## Import into DigiKey

Use **Upload a List** in DigiKey My Lists. Map **Part Number** to the part-number field and **Quantity** to the order quantity. Choose the manufacturer or DigiKey part-number field as appropriate for your parts. Select the option to skip the header row if the importer requests it. Check any unmatched PNs in the import preview. [DigiKey My Lists](https://www.digikey.com/en/mylists/) · [DigiKey file-mapping tutorial](https://www.youtube.com/watch?v=lA919Rqj6kA&t=47s)

## Limits

Google's `drive.file` scope limits discovery to spreadsheets accessible to this OAuth app. Exact-name duplicates within that scope stop the run. Finish spreadsheet edits before regenerating, since spreadsheet collaborators can edit between the program's read and update. The generated CSV is a snapshot of the inputs read in that run.

The first run creates the spreadsheet in the authorized account's Drive and sets its locale to United States for the generated formulas. If Drive reports `storageQuotaExceeded`, the authorized account must regain available storage before the spreadsheet can be created. [Google storage help](https://support.google.com/drive/answer/6374270)

Run the local tests from the repository root with `python3 -m unittest discover -s BOM -v`. The Google API calls in these tests use mock responses.
