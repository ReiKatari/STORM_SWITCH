#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
STORM SWITCH - AAPT2 XML String Pre-Validator.
Strict validation of all Android res/values*/strings.xml resource files:
- Valid XML syntax
- Zero unescaped apostrophes outside double quotes
- Zero illegal backslash escapes (only valid escapes allowed)
- Zero broken @string/ references
"""

import os
import sys
import glob
import re
import xml.etree.ElementTree as ET

def validate_all_strings(android_root=None):
    if not android_root:
        android_root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    res_dir = os.path.join(android_root, "app", "src", "main", "res")
    string_files = glob.glob(os.path.join(res_dir, "values*", "strings.xml"))

    if not string_files:
        print(f"ERROR: No strings.xml files found under {res_dir}")
        return 1

    # Collect all base string keys from default values/strings.xml
    base_file = os.path.join(res_dir, "values", "strings.xml")
    defined_names = set()
    if os.path.exists(base_file):
        try:
            tree = ET.parse(base_file)
            for elem in tree.getroot().iter():
                name = elem.attrib.get("name")
                if name:
                    defined_names.add(name)
        except Exception as e:
            print(f"ERROR: Failed to parse base strings.xml: {e}")
            return 1

    total_checked = 0
    total_issues = 0

    for sf in string_files:
        rel = os.path.relpath(sf, res_dir)
        with open(sf, "r", encoding="utf-8") as f:
            content = f.read()

        try:
            root = ET.fromstring(content)
        except Exception as e:
            print(f"[{rel}] XML SYNTAX ERROR: {e}")
            total_issues += 1
            continue

        # Extract string nodes
        pattern = re.compile(r'<string\s+name="([^"]+)"(?:[^>]*)>(.*?)</string>', re.DOTALL)
        for m in pattern.finditer(content):
            total_checked += 1
            sname = m.group(1)
            sval = m.group(2)
            stripped = sval.strip()
            is_quoted = stripped.startswith('"') and stripped.endswith('"') and len(stripped) >= 2

            # Check invalid escapes: \ not followed by valid escape char
            invalid_escapes = re.findall(r'\\([^nt\'"\\?u@])', sval)
            if invalid_escapes:
                print(f"[{rel}] {sname}: Invalid escape sequence: \\{invalid_escapes[0]}")
                total_issues += 1

            # Check unescaped apostrophe if not enclosed in quotes
            if not is_quoted:
                unescaped = re.findall(r"(?<!\\)'", sval)
                if unescaped:
                    print(f"[{rel}] {sname}: Found {len(unescaped)} unescaped apostrophe(s): {sval[:60]}")
                    total_issues += 1

            # Check broken @string/ reference
            if stripped.startswith("@string/"):
                ref = stripped.split("@string/")[1].strip()
                if ref not in defined_names:
                    print(f"[{rel}] {sname}: Broken string reference: @string/{ref}")
                    total_issues += 1

    print(f"Validated {len(string_files)} strings.xml files ({total_checked} strings). Total issues: {total_issues}")
    return 0 if total_issues == 0 else 1

if __name__ == "__main__":
    sys.exit(validate_all_strings())
