#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Synthetic real-engine IPC regression on Windows; not an app-compatibility test."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import time
import uuid

MAGIC = 0x59564E59

class Request(c.Structure):
    _fields_ = [(x, c.c_uint32) for x in ("magic", "version", "op", "key", "modifiers", "schema")] + [("owner", c.c_ubyte * 16)]

class Response(c.Structure):
    _fields_ = [(x, c.c_uint32) for x in ("magic", "version", "ok", "handled", "page", "highlighted", "count", "last_page", "cursor")] + [
        ("input", c.c_wchar * 1024), ("preedit", c.c_wchar * 1024), ("commit", c.c_wchar * 4096),
        ("candidates", (c.c_wchar * 256) * 10)]

def main():
    if os.name != "nt":
        raise SystemExit("This requires the native Windows broker.")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--profile-dir", type=Path)
    parser.add_argument("--check-learning", action="store_true",
                        help="Use a fresh isolated parent profile with learning pre-enabled")
    parser.add_argument("--namespace", required=True, help="Unique lowercase UUID for an isolated fixture broker")
    args = parser.parse_args()
    if len(args.namespace)!=32 or any(ch not in '0123456789abcdef' for ch in args.namespace):
        parser.error('namespace must be a lowercase 32-character hexadecimal UUID')
    k = c.WinDLL("kernel32", use_last_error=True)
    a = c.WinDLL("advapi32", use_last_error=True)
    k.GetCurrentProcess.restype = w.HANDLE
    k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, c.c_void_p, w.DWORD, w.DWORD, w.HANDLE]
    k.CreateFileW.restype = w.HANDLE
    k.ReadFile.argtypes = k.WriteFile.argtypes = [w.HANDLE, c.c_void_p, w.DWORD, c.POINTER(w.DWORD), c.c_void_p]
    k.CloseHandle.argtypes = [w.HANDLE]
    k.WaitNamedPipeW.argtypes = [w.LPCWSTR, w.DWORD]
    k.LocalFree.argtypes = [c.c_void_p]
    a.OpenProcessToken.argtypes = [w.HANDLE, w.DWORD, c.POINTER(w.HANDLE)]
    a.GetTokenInformation.argtypes = [w.HANDLE, c.c_int, c.c_void_p, w.DWORD, c.POINTER(w.DWORD)]
    a.ConvertSidToStringSidW.argtypes = [c.c_void_p, c.POINTER(w.LPWSTR)]
    token = w.HANDLE()
    assert a.OpenProcessToken(k.GetCurrentProcess(), 8, c.byref(token))
    size = w.DWORD()
    a.GetTokenInformation(token, 1, None, 0, c.byref(size))
    data = c.create_string_buffer(size.value)
    assert a.GetTokenInformation(token, 1, data, size, c.byref(size))
    sid = w.LPWSTR()
    assert a.ConvertSidToStringSidW(c.cast(data, c.POINTER(c.c_void_p))[0], c.byref(sid))
    session = w.DWORD()
    assert k.ProcessIdToSessionId(os.getpid(), c.byref(session))
    pipe_base = rf"\\.\pipe\YANVY-v{{}}-{sid.value}-{session.value}-test-{args.namespace}"
    pipe = pipe_base.format(10)
    k.LocalFree(sid)
    k.CloseHandle(token)
    checks = []

    def check(name, ok):
        if not ok:
            raise AssertionError(name)
        checks.append({"name": name, "status": "PASS"})

    def call(owner, op, key=0, schema=0, raw_version=2, endpoint=10, modifiers=0):
        q = Request(MAGIC, raw_version, op, key, modifiers, schema, (c.c_ubyte * 16).from_buffer_copy(owner.bytes_le))
        handle = w.HANDLE(-1).value
        for _ in range(100):
            handle = k.CreateFileW(pipe_base.format(endpoint), 0xC0000000, 0, None, 3, 0, None)
            if handle != w.HANDLE(-1).value:
                break
            time.sleep(.02)
        if handle == w.HANDLE(-1).value:
            raise OSError(c.get_last_error(), "Broker pipe unavailable")
        try:
            count = w.DWORD()
            assert k.WriteFile(handle, c.byref(q), c.sizeof(q), c.byref(count), None)
            r = Response()
            assert k.ReadFile(handle, c.byref(r), c.sizeof(r), c.byref(count), None)
            assert count.value == c.sizeof(r)
            ack = c.c_ubyte(1)
            k.WriteFile(handle, c.byref(ack), 1, c.byref(count), None)
            return r
        finally:
            k.CloseHandle(handle)

    # A clean test profile compiles its fixed dictionaries before exposing the
    # pipe. Bound startup separately; normal requests retain the short timeout.
    startup_deadline = time.monotonic() + 30
    while not k.WaitNamedPipeW(pipe, 100):
        if time.monotonic() >= startup_deadline:
            raise OSError(c.get_last_error(), "Broker did not become ready within 30 seconds")
        time.sleep(.05)
    check("cross_arch_protocol_layout", c.sizeof(Request) == 40 and c.sizeof(Response) == 17444)
    one, two = uuid.uuid4(), uuid.uuid4()
    for endpoint in range(2,10):
        check(f"legacy_v{endpoint}_focus",call(one,1,schema=1,endpoint=endpoint).ok==1)
        check(f"legacy_v{endpoint}_real_input",call(one,2,ord('n'),schema=1,endpoint=endpoint).input=='n')
        check(f"legacy_v{endpoint}_shared_state",call(one,4,schema=1).input=='n')
        call(one,3,schema=1,endpoint=endpoint)
    check("legacy_owner_focus",call(one,1,schema=1,endpoint=3).ok==1)
    call(one,2,ord('n'),schema=1,endpoint=4)
    check("legacy_other_owner_clears",not call(two,1,schema=1,endpoint=5).input)
    check("legacy_stale_owner_rejected",not call(one,2,ord('i'),schema=1,endpoint=6).ok)
    check("first_focus_has_no_old_composition", call(one, 1).input == "")
    for key in "wqvb":
        r = call(one, 2, ord(key))
    check("real_wubi86_candidates", [r.candidates[i].value for i in range(2)] == ["你好", "您好"])
    check("number_selects_second_candidate", call(one, 2, ord("2")).commit == "您好")
    for key in "wqvb":
        r = call(one, 2, ord(key))
    check("space_commits_once", call(one, 2, 32).commit == "你好" and call(one, 4).commit == "")
    for key in "yygy":
        r = call(one, 9, ord(key))
        check(f"replay_{len(r.input)}_never_commits", r.ok == 1 and r.commit == "")
    check("replay_restores_wubi_code_without_auto_commit", r.input == "yygy" and r.candidates[0].value == "文")
    check("replayed_code_remains_selectable", call(one, 2, ord(" ")).commit == "文")
    check("shifted_ellipsis", call(one, 6, ord("^"), modifiers=1).commit == "……")
    yuan = call(one, 6, ord("$"), modifiers=1)
    check("shifted_yuan", yuan.commit == "￥" or
          (yuan.count and yuan.candidates[0].value == "￥" and call(one, 2, ord(" ")).commit == "￥"))
    call(one, 2, ord("w"))
    check("new_focus_discards_other_document_preedit", call(two, 1, schema=1).input == "")
    check("stale_owner_cannot_send_keys", not call(one, 2, ord("q")).ok)
    for key in "nihao":
        r = call(two, 2, ord(key), schema=1)
    check("real_pinyin_candidates", r.candidates[0].value == "你好")
    before_settings = call(two, 4, schema=1)
    settings = call(uuid.UUID(int=0), 5)
    expected_settings = Response()
    expected_settings.magic, expected_settings.version, expected_settings.ok = MAGIC, 2, 1
    expected_settings.handled = 0x80004001  # E_NOTIMPL: general engine fixture cannot launch production UI.
    check("settings_action_reply_has_no_input_snapshot", bytes(settings) == bytes(expected_settings))
    check("settings_action_preserves_owner_and_real_engine_state", bytes(call(two, 4, schema=1)) == bytes(before_settings))
    malformed_settings = call(one, 5, key=65)
    expected_settings.handled = 0x80070057  # E_INVALIDARG; no arbitrary command/argument channel.
    check("malformed_settings_action_is_rejected_without_state", bytes(malformed_settings) == bytes(expected_settings))
    check("settings_error_preserves_existing_input_owner", bytes(call(two, 4, schema=1)) == bytes(before_settings))
    call(one, 3)
    check("old_focus_out_does_not_clear_new_focus", call(two, 4).input == "nihao")
    r = call(two, 2, 0xFF08)
    check("backspace_edits_current_owner_only", r.input == "niha")
    r = call(two, 2, 0xFF1B)
    check("escape_cancels_without_commit", r.input == "" and r.commit == "")
    for key in "nihao":
        call(two, 2, ord(key))
    r = call(two, 1, schema=0)
    check("schema_switch_cancels_pending_text", not r.input and not r.commit)
    for schema,keys in ((2,"nihc"),(3,"nihk"),(4,"nihk")):
        check(f"double_pinyin_{schema}_focus_is_empty",not call(two,1,schema=schema).input)
        for key in keys:r=call(two,2,ord(key),schema=schema)
        check(f"double_pinyin_{schema}_real_candidates",r.candidates[0].value=="你好")
        check(f"double_pinyin_{schema}_space_commit",call(two,2,32,schema=schema).commit=="你好")
    call(two,1,schema=0)
    for _ in range(10):
        for key in "wqvb":
            call(two, 2, ord(key))
        check("second_candidate_is_committed", call(two, 2, ord("2")).commit == "您好")
    for key in "wqvb":
        r = call(two, 2, ord(key))
    check("no_learning_candidate_order", r.candidates[0].value == "你好")
    call(two, 3)
    profile = args.profile_dir if args.profile_dir else args.root / "profile"
    files = [p for p in profile.rglob("*") if p.is_file()]
    marker = "YANVY_SYNTHETIC_CANARY_582931"
    for key in marker:
        call(two, 2, ord(key))
    call(two, 2, 0xFF0D)
    call(two, 3)
    files = [p for p in profile.rglob("*") if p.is_file()]
    check("no_userdb_in_broker_profile", not any("userdb" in p.name for p in profile.rglob("*")))
    check("no_body_logs_in_broker_profile", not any(p.suffix in (".log", ".jsonl", ".dmp") for p in files))
    check("synthetic_canary_not_persisted", not any(marker.encode() in p.read_bytes() for p in files))
    if args.check_learning:
        if not args.profile_dir or args.profile_dir.name != "profile":
            parser.error("--check-learning requires the fixture user's profile subfolder")
        learning_file = profile.parent / "local-learning" / "phrases-v1.dat"
        check("legacy_input_has_not_learned", not learning_file.exists())
        call(one, 1)
        scope = 0x10000000
        receipt = 318
        def type_wubi():
            for key in "wqvb":
                result = call(one, 6, ord(key), modifiers=scope)
            return result
        type_wubi()
        result = call(one, 7, (receipt << 16) | 1, modifiers=scope)
        check("modern_mouse_choice_requests_receipt", result.ok == 3 and result.commit == "您好")
        check("other_owner_cannot_confirm", call(two, 8, receipt).ok == 0)
        check("legacy_endpoint_cannot_confirm", call(one, 8, receipt, endpoint=9).ok == 0)
        check("prepared_phrase_not_written", not learning_file.exists())
        check("applied_phrase_receipt_accepted", call(one, 8, receipt).ok == 1)
        check("learning_receipt_is_not_replayable", call(one, 8, receipt).ok == 0)
        for _ in range(100):
            if learning_file.exists():
                break
            time.sleep(.02)
        check("acknowledged_phrase_written_as_ciphertext",
              learning_file.exists() and "您好".encode() not in learning_file.read_bytes())
        check("modern_candidate_order_reflects_applied_phrase", type_wubi().candidates[0].value == "您好")
        result = call(one, 6, ord("1"), modifiers=0)
        check("scope_failure_preserves_code_at_wire_boundary",
              result.ok == 5 and result.input == "wqvb" and not result.commit and result.candidates[0].value == "你好")
        result = call(one, 6, ord("1"), modifiers=scope)
        check("repeated_choice_selects_the_fixed_candidate_shown", result.commit == "你好")
        for key in "wqvb":
            result = call(one, 2, ord(key), modifiers=scope, endpoint=9)
        check("old_loaded_tip_cannot_enable_learning", result.ok == 1 and result.candidates[0].value == "你好")
        call(one, 3)
        check("personal_store_kept_outside_fixed_rime_profile",
              not any(p.name == learning_file.name for p in profile.rglob("*")))
    report = {"tested_at_utc": datetime.now(timezone.utc).isoformat(),
              "scope": "Windows native broker, local IPC and real librime. No real application or installation compatibility implied.",
              "server_sha256": hashlib.sha256((args.root / "YANVY-Server.exe").read_bytes()).hexdigest(),
              "checks": checks, "profile_files": sorted(str(p.relative_to(profile)) for p in files)}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"{len(checks)} Windows broker checks PASS")

if __name__ == "__main__":
    main()
