#!/usr/bin/env python3
"""Regression tests for the definition JSON trust-boundary schema."""

import gzip
import io
import json
import re
import sys
import tarfile
import tempfile
import contextlib
import os
import zlib
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts" / "gen"))

import definition_json
import gen_definitions
import import_definitions


def valid_payload():
    return {
        "format": definition_json.FORMAT,
        "format_version": definition_json.FORMAT_VERSION,
        "azarashi_version": "0.17.1",
        "tables": [
            {
                "module": "azarashi.definitions.qzss.dcr.test_table",
                "name": "qzss_dcr_jma_test_table",
                "undefined": "Undefined test label (Code: %d)",
                "entries": [
                    {"key": 1, "value": "警報"},
                    {"key": 2, "value": "Warning\nsecond line"},
                ],
            }
        ],
    }


def overflowing_entries():
    return [
        {"key": key, "value": f"{key:04d}abcdefghijklmnopqrstuvwxyz{key:04d}"}
        for key in range(2000)
    ]


def payload_bytes(payload):
    return json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def add_tar_bytes(archive, name, data):
    info = tarfile.TarInfo(name)
    info.size = len(data)
    archive.addfile(info, io.BytesIO(data))


def write_json_archive(path, payload, extra_member=False):
    with tarfile.open(path, "w:gz") as archive:
        add_tar_bytes(archive, "definitions.json", payload_bytes(payload))
        add_tar_bytes(archive, ".azarashi-version", b"0.17.1\n")
        if extra_member:
            add_tar_bytes(archive, "src/definition/qzss_dcr_jma_test_table.h", b"injected")


def write_truncated_oversized_json_archive(path):
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w") as archive:
        add_tar_bytes(archive, "definitions.json", b"")
    header = bytearray(buffer.getvalue()[:512])
    oversized = definition_json.MAX_JSON_BYTES + 2048
    header[124:136] = oct(oversized)[2:].encode("ascii").rjust(11, b"0") + b"\0"
    header[148:156] = b"        "
    checksum = sum(header)
    header[148:156] = oct(checksum)[2:].encode("ascii").rjust(6, b"0") + b"\0 "
    path.write_bytes(gzip.compress(bytes(header)))


def write_header_archive(path):
    with tarfile.open(path, "w:gz") as archive:
        add_tar_bytes(archive, ".azarashi-version", b"0.17.1\n")
        add_tar_bytes(archive, "src/definition/_index.h", b"// index\n")
        add_tar_bytes(archive, "src/definition/qzss_dcr_jma_test_table.h", b"// generated\n")


class DefinitionJsonTest(unittest.TestCase):
    def test_valid_payload_passes_schema_validation(self):
        definition_json.validate_definition_data(valid_payload())

    def test_schema_accepts_ublox_table_name(self):
        payload = valid_payload()
        payload["tables"][0]["module"] = "azarashi.definitions.qzss.ubx.test_table"
        payload["tables"][0]["name"] = "ublox_qzss_test_table"
        definition_json.validate_definition_data(payload)

    def test_array_bounds_do_not_add_base_and_size(self):
        entries = {key: "x" for key in range(65525, 65536)}
        expected = "id < TEST_TABLE_BASE || id - TEST_TABLE_BASE >= TEST_TABLE_SIZE"
        for emitter in (gen_definitions.emit_array, gen_definitions.emit_array_optional):
            body = emitter("test_table", entries, "TEST_TABLE", "uint16_t")
            self.assertIn(expected, body)
            self.assertNotIn("id >= TEST_TABLE_BASE + TEST_TABLE_SIZE", body)

    def test_extract_omits_non_scalar_values(self):
        class Table(dict):
            pass

        table = Table({0: None, 1: "警報", 2: 3.5})
        table.undefined = "Undefined test label (Code: %d)"
        with mock.patch.object(gen_definitions, "find_def_path", return_value=""), \
                mock.patch.object(
                    gen_definitions,
                    "iter_definition_modules",
                    return_value=["azarashi.definitions.qzss.dcr.test_table"],
                ), \
                mock.patch.object(
                    gen_definitions,
                    "tables_of",
                    return_value=[("qzss_dcr_jma_test_table", table)],
                ), \
                mock.patch.object(gen_definitions, "get_azarashi_version", return_value="0.17.1"):
            data = gen_definitions.extract_definitions()

        self.assertEqual(
            data["tables"][0]["entries"],
            [{"key": 1, "value": "警報"}, {"key": 2, "value": "3.5"}],
        )

    def test_package_scan_import_error_fails_instead_of_hiding_tables(self):
        with tempfile.TemporaryDirectory() as temporary:
            package = Path(temporary) / "testdefs"
            broken = package / "brokenpkg"
            broken.mkdir(parents=True)
            (package / "__init__.py").write_text("", encoding="utf-8")
            (broken / "__init__.py").write_text(
                "raise ImportError('broken package')\n", encoding="utf-8"
            )

            sys.path.insert(0, temporary)
            try:
                with mock.patch.object(gen_definitions, "BASE_MOD", "testdefs"), \
                        self.assertRaises(RuntimeError) as raised:
                    list(gen_definitions.iter_definition_modules(str(package)))
            finally:
                sys.path.remove(temporary)
                sys.modules.pop("testdefs", None)
                sys.modules.pop("testdefs.brokenpkg", None)

        self.assertIn("failed to import definition package", str(raised.exception))

    def test_extract_failure_stops_before_incomplete_json(self):
        class Table(dict):
            pass

        table = Table({1: "警報"})
        table.undefined = None
        modules = [
            "azarashi.definitions.qzss.dcr.good_table",
            "azarashi.definitions.qzss.dcr.broken_table",
        ]

        def tables_or_error(modname):
            if modname.endswith("good_table"):
                return [("qzss_dcr_jma_test_table", table)]
            raise RuntimeError("broken module")

        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(gen_definitions, "find_def_path", return_value=""), \
                mock.patch.object(gen_definitions, "iter_definition_modules", return_value=modules), \
                mock.patch.object(gen_definitions, "tables_of", side_effect=tables_or_error), \
                mock.patch.object(gen_definitions, "get_azarashi_version", return_value="0.17.1"), \
                mock.patch.object(gen_definitions, "write_version_marker"):
            output = Path(temporary) / "definitions.json"
            with self.assertRaises(RuntimeError) as raised:
                gen_definitions.dump_definitions_json(str(output))

        self.assertIn("failed to extract definitions", str(raised.exception))
        self.assertFalse(output.exists())

    def test_import_accepts_valid_json_and_writes_canonical_json(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "definitions.tar.gz"
            output = root / "canonical.json"
            write_json_archive(archive, valid_payload())

            tables = import_definitions.import_definition_json(archive, output, "0.17.1")

            self.assertEqual(tables, 1)
            self.assertLessEqual(output.stat().st_size, definition_json.MAX_JSON_BYTES)
            expected = (
                '{"azarashi_version":"0.17.1","format":"azarac-definitions-json",'
                '"format_version":1,"tables":[{"entries":[{"key":1,"value":"警報"},'
                '{"key":2,"value":"Warning\\nsecond line"}],'
                '"module":"azarashi.definitions.qzss.dcr.test_table",'
                '"name":"qzss_dcr_jma_test_table",'
                '"undefined":"Undefined test label (Code: %d)"}]}\n'
            )
            self.assertEqual(output.read_text(encoding="utf-8"), expected)

    def assert_import_rejected(self, payload, expected_message):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "definitions.tar.gz"
            write_json_archive(archive, payload)
            with self.assertRaises(ValueError) as raised:
                import_definitions.import_definition_json(
                    archive, root / "out.json", "0.17.1"
                )
            self.assertIn(expected_message, str(raised.exception))

    def test_import_rejects_non_integer_format_version(self):
        payload = valid_payload()
        payload["format_version"] = 1.0
        self.assert_import_rejected(payload, "expected integer 1")

    def test_import_rejects_wrong_types(self):
        payload = valid_payload()
        payload["tables"][0]["entries"][0]["key"] = "1"
        self.assert_import_rejected(payload, "expected integer")

    def test_import_rejects_out_of_range_key(self):
        payload = valid_payload()
        payload["tables"][0]["entries"][0]["key"] = 1 << 64
        self.assert_import_rejected(payload, "outside unsigned 64-bit range")

    def test_import_rejects_unexpected_string_character(self):
        payload = valid_payload()
        payload["tables"][0]["entries"][0]["value"] += "\u202e"
        self.assert_import_rejected(payload, "unexpected character")

    def test_import_rejects_overlong_string(self):
        payload = valid_payload()
        payload["tables"][0]["entries"][0]["value"] = "x" * (
            definition_json.MAX_VALUE_BYTES + 1
        )
        self.assert_import_rejected(payload, "string is too long")

    def test_import_rejects_duplicate_entry_key(self):
        payload = valid_payload()
        payload["tables"][0]["entries"].append({"key": 1, "value": "duplicate"})
        self.assert_import_rejected(payload, "duplicate entry key")

    def test_import_rejects_oversized_member_before_reading_past_header(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "definitions.tar.gz"
            write_truncated_oversized_json_archive(archive)
            with self.assertRaises(ValueError) as raised:
                import_definitions.import_definition_json(
                    archive, root / "out.json", "0.17.1"
                )
            self.assertIn("uncompressed data exceeds", str(raised.exception))

    def test_import_rejects_unexpected_archive_member(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "definitions.tar.gz"
            write_json_archive(archive, valid_payload(), extra_member=True)
            with self.assertRaises(ValueError) as raised:
                import_definitions.import_definition_json(
                    archive, root / "out.json", "0.17.1"
                )
            self.assertIn("Unexpected definition artifact member", str(raised.exception))

    def test_import_rejects_version_mismatch(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "definitions.tar.gz"
            write_json_archive(archive, valid_payload())
            with self.assertRaises(ValueError) as raised:
                import_definitions.import_definition_json(
                    archive, root / "out.json", "0.17.0"
                )
            self.assertIn("version does not match", str(raised.exception))

    def test_header_import_removes_stale_generated_headers_and_preserves_manual_headers(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "rendered.tar.gz"
            write_header_archive(archive)
            checkout = root / "checkout"
            definition = checkout / "src" / "definition"
            manual = definition / "manual"
            manual.mkdir(parents=True)
            manual_file = manual / "ublox_qzss_svid_prn_map.h"
            manual_file.write_text("// manual\n", encoding="utf-8")
            stale = definition / "qzss_dcr_jma_stale.h"
            stale.write_text("// stale\n", encoding="utf-8")

            import_definitions.import_definitions(archive, checkout, "0.17.1")

            self.assertEqual(
                (definition / "qzss_dcr_jma_test_table.h").read_text(encoding="utf-8"),
                "// generated\n",
            )
            self.assertFalse(stale.exists())
            self.assertTrue(manual_file.is_file())

    def test_header_import_accepts_ublox_generated_headers(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "rendered.tar.gz"
            with tarfile.open(archive, "w:gz") as output_archive:
                add_tar_bytes(output_archive, ".azarashi-version", b"0.17.1\n")
                add_tar_bytes(output_archive, "src/definition/_index.h", b"// index\n")
                add_tar_bytes(output_archive, "src/definition/ublox_qzss_test_table.h", b"// ublox\n")
            checkout = root / "checkout"
            definition = checkout / "src" / "definition"
            definition.mkdir(parents=True)
            stale = definition / "ublox_qzss_stale.h"
            stale.write_text("// stale\n", encoding="utf-8")

            import_definitions.import_definitions(archive, checkout, "0.17.1")

            self.assertEqual(
                (definition / "ublox_qzss_test_table.h").read_text(encoding="utf-8"),
                "// ublox\n",
            )
            self.assertFalse(stale.exists())

    def test_array_strategy_remains_below_u16_top_boundary(self):
        keys = list(range(0xFFFF - 11, 0xFFFF))

        self.assertEqual(gen_definitions.choose(keys), "array")
        body = gen_definitions.emit_array(
            "test_table", {key: "x" for key in keys}, "TEST_TABLE", "uint16_t"
        )
        self.assertIn("id >= TEST_TABLE_BASE + TEST_TABLE_SIZE", body)

    def test_array_strategy_rejects_full_key_type_range(self):
        self.assertEqual(gen_definitions.choose(list(range(0x100))), "binary_search")
        self.assertEqual(gen_definitions.choose(list(range(0x10000))), "binary_search")

    def test_renderer_uses_wrap_safe_array_bound_at_u16_top_boundary(self):
        keys = list(range(0xFFFF - 10, 0x10000))
        self.assertEqual(gen_definitions.choose(keys), "array")
        payload = valid_payload()
        payload["tables"][0]["entries"] = [
            {"key": key, "value": f"label {key}"}
            for key in keys
        ]

        with tempfile.TemporaryDirectory() as temporary:
            out_dir = Path(temporary) / "definition"
            gen_definitions.render_definitions(payload, out_dir, write_version=False)

            text = (out_dir / "qzss_dcr_jma_test_table.h").read_text(encoding="utf-8")
            self.assertIn("strategy array", text)
            self.assertIn(
                "id - QZSS_DCR_JMA_TEST_TABLE_BASE >= QZSS_DCR_JMA_TEST_TABLE_SIZE",
                text,
            )
            self.assertNotIn(
                "id >= QZSS_DCR_JMA_TEST_TABLE_BASE + QZSS_DCR_JMA_TEST_TABLE_SIZE",
                text,
            )

    def test_renderer_accepts_compressible_input_larger_than_u16_pool_range(self):
        entries = [
            {"key": key, "value": f"{key % 100} common shared regional suffix"}
            for key in range(2000)
        ]
        payload = valid_payload()
        payload["tables"][0]["entries"] = entries
        raw_pool_bytes = sum(len(entry["value"].encode("utf-8")) + 1 for entry in entries)
        self.assertGreater(raw_pool_bytes, gen_definitions.MAX_POOL_OFFSET)

        with tempfile.TemporaryDirectory() as temporary:
            out_dir = Path(temporary) / "definition"
            gen_definitions.render_definitions(payload, out_dir, write_version=False)

            header = out_dir / "qzss_dcr_jma_test_table.h"
            self.assertTrue(header.is_file())
            text = header.read_text(encoding="utf-8")
            self.assertIn("PARENT_POOL", text)
            all_offsets = [
                int(match)
                for match in re.findall(r"^\s+\{(\d+)u(?:, \d+u)?\}", text, re.MULTILINE)
            ]
            self.assertLessEqual(max(all_offsets), gen_definitions.MAX_POOL_OFFSET)
            table_match = re.search(
                r"QZSS_DCR_JMA_TEST_TABLE_TABLE\[\][^=]*= \{(.*?)\n\};",
                text,
                re.DOTALL,
            )
            self.assertIsNotNone(table_match)
            offsets = [
                int(match)
                for match in re.findall(r"^\s+\{(\d+)u(?:, \d+u)?\}", table_match.group(1), re.MULTILINE)
            ]
            self.assertEqual(len(offsets), len(entries))
            self.assertLessEqual(max(offsets), gen_definitions.MAX_POOL_OFFSET)

    def test_renderer_rejects_pool_offsets_that_do_not_fit_u16(self):
        payload = valid_payload()
        payload["tables"][0]["entries"] = overflowing_entries()

        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaises(ValueError) as raised:
                gen_definitions.render_definitions(
                    payload, Path(temporary) / "definition", write_version=False
                )
            self.assertIn("uint16_t range", str(raised.exception))

    def test_renderer_failure_leaves_existing_headers_untouched(self):
        payload = valid_payload()
        overflowing_table = dict(payload["tables"][0])
        overflowing_table["name"] = "qzss_dcr_jma_overflow_table"
        overflowing_table["entries"] = overflowing_entries()
        payload["tables"].append(overflowing_table)

        with tempfile.TemporaryDirectory() as temporary:
            out_dir = Path(temporary) / "definition"
            out_dir.mkdir()
            existing = out_dir / "qzss_dcr_jma_test_table.h"
            existing.write_text("// old version\n", encoding="utf-8")

            with self.assertRaises(ValueError):
                gen_definitions.render_definitions(payload, out_dir, write_version=False)

            self.assertEqual(existing.read_text(encoding="utf-8"), "// old version\n")

    def test_renderer_preserves_manual_headers_and_removes_stale_generated_headers(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            out_dir = root / "definition"
            manual = out_dir / "manual"
            manual.mkdir(parents=True)
            for name in (
                "ublox_qzss_svid_prn_map.h",
                "qzss_dcx_camf_a3_provider_identifier.h",
            ):
                (manual / name).write_text("// hand-written test fixture\n", encoding="utf-8")
            stale = out_dir / "qzss_dcr_jma_stale.h"
            stale.write_text("// stale generated header\n", encoding="utf-8")

            gen_definitions.render_definitions(valid_payload(), out_dir, write_version=False)

            generated = out_dir / "qzss_dcr_jma_test_table.h"
            self.assertTrue(generated.is_file())
            self.assertFalse(stale.exists())
            self.assertTrue((manual / "ublox_qzss_svid_prn_map.h").is_file())
            index = (out_dir / "_index.h").read_text(encoding="utf-8")
            self.assertIn('#include "qzss_dcr_jma_test_table.h"', index)
            self.assertIn('#include "manual/ublox_qzss_svid_prn_map.h"', index)
            self.assertIn('#include "manual/qzss_dcx_camf_a3_provider_identifier.h"', index)



    def test_bounded_gzip_stream_enforces_exact_and_plus_one_stream_limits(self):
        payload = b"x" * 2048
        with tempfile.TemporaryDirectory() as tmp:
            archive_path = Path(tmp) / "exact.gz"
            archive_path.write_bytes(gzip.compress(payload))

            self.assertEqual(
                import_definitions.read_bounded_gzip_stream(archive_path, 4096, len(payload)),
                payload,
            )
            with self.assertRaisesRegex(ValueError, "exceeds"):
                import_definitions.read_bounded_gzip_stream(
                    archive_path, 4096, len(payload) - 1
                )

    def test_bounded_gzip_stream_enforces_exact_and_plus_one_compressed_limits(self):
        compressed = gzip.compress(b"hello world")
        with tempfile.TemporaryDirectory() as tmp:
            archive_path = Path(tmp) / "exact_compressed.gz"
            archive_path.write_bytes(compressed)

            self.assertEqual(
                import_definitions.read_bounded_gzip_stream(
                    archive_path, len(compressed), 1024
                ),
                b"hello world",
            )
            with self.assertRaisesRegex(ValueError, "compressed data exceeds"):
                import_definitions.read_bounded_gzip_stream(
                    archive_path, len(compressed) - 1, 1024
                )

    def test_import_rejects_large_pax_headers_before_tarfile_open(self):
        for typeflag in (b"x", b"g"):
            with self.subTest(typeflag=typeflag):
                buf = io.BytesIO()
                with tarfile.open(fileobj=buf, mode="w:gz", format=tarfile.PAX_FORMAT) as tf:
                    pax_body = b"64000 comment=" + b"a" * 63980 + b"\n"
                    info = tarfile.TarInfo("PaxHeaders.0/test")
                    info.type = typeflag
                    info.size = len(pax_body)
                    tf.addfile(info, io.BytesIO(pax_body))
                    ver = b"0.17.1\n"
                    vinfo = tarfile.TarInfo(".azarashi-version")
                    vinfo.size = len(ver)
                    tf.addfile(vinfo, io.BytesIO(ver))

                with tempfile.TemporaryDirectory() as tmp:
                    archive_path = Path(tmp) / "pax.tar.gz"
                    archive_path.write_bytes(buf.getvalue())
                    out_path = Path(tmp) / "out.json"
                    with mock.patch.object(
                        import_definitions, "MAX_JSON_ARTIFACT_BYTES", 1024
                    ), mock.patch.object(
                        import_definitions, "MAX_STREAM_OVERHEAD_BYTES", 1024
                    ), mock.patch.object(
                        import_definitions.tarfile,
                        "open",
                        side_effect=AssertionError("tarfile.open should not be called"),
                    ):
                        with self.assertRaisesRegex(ValueError, "exceeds"):
                            import_definitions.import_definition_json(
                                archive_path, out_path, "0.17.1"
                            )

    def test_main_rejects_non_gzip_corrupt_and_truncated_gzip(self):
        valid_gz = gzip.compress(b"valid payload data" * 10)
        cases = [
            ("non_gzip", b"not a gzip stream at all", gzip.BadGzipFile),
            (
                "invalid_deflate",
                valid_gz[:10] + b"\x03\xff\xff\xff" + b"\x00" * 8,
                zlib.error,
            ),
            ("truncated_gzip", valid_gz[:-5], EOFError),
        ]
        for label, content, expected_exc in cases:
            with self.subTest(case=label):
                with tempfile.TemporaryDirectory() as tmp:
                    archive_path = Path(tmp) / f"{label}.tar.gz"
                    archive_path.write_bytes(content)
                    out_path = Path(tmp) / "out.json"
                    with self.assertRaises(expected_exc):
                        import_definitions.read_bounded_gzip_stream(archive_path, 4096, 4096)

                    stderr = io.StringIO()
                    with contextlib.redirect_stderr(stderr):
                        rc = import_definitions.main(
                            [
                                str(archive_path),
                                "--json-out",
                                str(out_path),
                                "--expected-version",
                                "0.17.1",
                            ]
                        )
                    self.assertEqual(rc, 2)
                    self.assertIn("import_definitions: error:", stderr.getvalue())

    def test_bounded_gzip_stream_rejects_concatenated_overflow_and_trailing_garbage(self):
        with tempfile.TemporaryDirectory() as tmp:
            concat_path = Path(tmp) / "concat.gz"
            concat_path.write_bytes(gzip.compress(b"a" * 60) + gzip.compress(b"b" * 60))
            with self.assertRaisesRegex(ValueError, "exceeds"):
                import_definitions.read_bounded_gzip_stream(concat_path, 4096, 100)

            trailing_path = Path(tmp) / "trailing.gz"
            trailing_path.write_bytes(gzip.compress(b"ok") + b"garbage")
            with self.assertRaises(gzip.BadGzipFile):
                import_definitions.read_bounded_gzip_stream(trailing_path, 4096, 1024)

    @unittest.skipIf(
        not (hasattr(os, "symlink") and hasattr(os, "O_NOFOLLOW")),
        "os.symlink and os.O_NOFOLLOW are required",
    )
    def test_bounded_gzip_stream_rejects_symlink_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / "target.gz"
            target.write_bytes(gzip.compress(b"hello"))
            link = Path(tmp) / "link.gz"
            try:
                os.symlink(target, link)
            except OSError as exc:
                self.skipTest(f"cannot create symlink: {exc}")
            with self.assertRaises((OSError, ValueError)):
                import_definitions.read_bounded_gzip_stream(link, 4096, 1024)

    @unittest.skipIf(not hasattr(os, "mkfifo"), "os.mkfifo not available")
    def test_bounded_gzip_stream_rejects_fifo_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            fifo_path = Path(tmp) / "pipe.gz"
            os.mkfifo(fifo_path)
            with self.assertRaisesRegex(ValueError, "not a regular file"):
                import_definitions.read_bounded_gzip_stream(fifo_path, 4096, 1024)


if __name__ == "__main__":
    unittest.main()
