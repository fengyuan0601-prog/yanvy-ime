#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Run the actual NSIS flow with synthetic callbacks and an isolated HKCU key.

This is not a system install/uninstall or TSF compatibility test. Every file
stays in a new fixture directory; no production registration or broker call.
"""
import argparse
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
import winreg

ROOT=Path(__file__).resolve().parents[1]
PRODUCT_KEY=r'Software\Microsoft\Windows\CurrentVersion\Uninstall\YANVY'

def cancel_pending_delete(root):
    """Drop restart deletions this fixture queued under its own directory."""
    name='PendingFileRenameOperations'
    path=r'SYSTEM\CurrentControlSet\Control\Session Manager'
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,path,0,winreg.KEY_READ|winreg.KEY_SET_VALUE|winreg.KEY_WOW64_64KEY) as key:
        try:items=winreg.QueryValueEx(key,name)[0]
        except FileNotFoundError:return
        prefix=str(root).lower()
        kept=[]
        for source,target in zip(items[0::2],items[1::2]):
            if not target and source.lower().removeprefix('\\??\\').startswith(prefix):continue
            kept+=[source,target]
        if kept:winreg.SetValueEx(key,name,0,winreg.REG_MULTI_SZ,kept)
        else:winreg.DeleteValue(key,name)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fixture-binary',type=Path,required=True)
    parser.add_argument('--makensis',type=Path,required=True)
    parser.add_argument('--temp-dir',type=Path,required=True)
    parser.add_argument('--scenario',action='append',help='Run only the named scenario; may be repeated.')
    a=parser.parse_args()
    base=a.temp_dir.resolve()/('yanvy-transaction-'+uuid.uuid4().hex)
    assert base.is_relative_to(a.temp_dir.resolve()) and not base.exists()
    base.mkdir(parents=True)
    ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)
    read_ini=ctypes.windll.kernel32.GetPrivateProfileStringW
    read_ini.argtypes=[ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_uint32,ctypes.c_wchar_p]
    read_ini.restype=ctypes.c_uint32
    scenarios=('x86-check-failure','check-failure','check-crash','registration-failure','rollback-failure',
               'rollback-unregister-failure','legacy-registration-failure','legacy-rollback-failure',
               'success','reinstall-without-reboot','legacy-key-success','unicode-success','unsafe-previous','retire-failure','uninstall-failure','wrong-runtime-target','metadata-failure',
               'repair-success','repair-relocate','repair-register-failure','repair-metadata-failure',
               'repair-locked-dll','repair-missing-uninstaller','repair-without-verification','settings-entries-warning',
               'uninstall-locked-file')
    if a.scenario and not set(a.scenario).issubset(scenarios):parser.error('Unknown scenario')
    for scenario in scenarios:
        if a.scenario and scenario not in a.scenario:continue
        root=base/('选择位置 测试' if scenario=='unicode-success' else 'standard')/scenario
        stage=root/'stage';old=root/'old';new=root/'new';stage.mkdir(parents=True);old.mkdir()
        # The real elevated bootstrap has already created this empty protected
        # version directory before invoking the NSIS payload.
        if scenario!='wrong-runtime-target':new.mkdir()
        key_path='Software\\YANVY-Installer-Fixture\\'+uuid.uuid4().hex
        previous_key_path=key_path+'-legacy' if scenario in ('legacy-key-success','legacy-registration-failure') else key_path
        def read_key(name,path=key_path):
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,path,0,winreg.KEY_READ|winreg.KEY_WOW64_64KEY) as key:return winreg.QueryValueEx(key,name)[0]
        for folder in (stage,old):
            for name in ('YANVY-Server.exe','YANVY-Setup.exe','YANVY-Settings.exe','YANVY-Check-x86.exe','Uninstall.exe'):shutil.copy2(a.fixture_binary,folder/name)
            (folder/'YANVY-INSTALL-MARKER.txt').write_text('YANVY fixture\n')
        # An old writable directory may be tampered with. Every path through
        # setup must use the current helper, even during rollback.
        for name in ('YANVY-Setup.exe','Uninstall.exe'):
            (old/name).write_bytes(b'not an executable: never run old code')
        (stage/'TESTING.txt').write_text('Synthetic NSIS transaction fixture only.\n')
        (old/'settings.ini').write_text('[display]\nfont_size=23\ntheme=2\nunknown=preserve-only-in-old\n',encoding='ascii')
        (old/'keep.txt').write_text('unrelated old file must survive')
        if scenario=='unsafe-previous':(old/'YANVY-INSTALL-MARKER.txt').unlink()
        if scenario=='check-failure':(stage/'check-result.txt').write_text('1')
        if scenario=='x86-check-failure':(stage/'x86-check-result.txt').write_text('1')
        if scenario=='check-crash':(stage/'check-result.txt').write_text('-1073741795')  # 0xC000001D, simulated exception status
        if scenario=='settings-entries-warning':(stage/'settings-entries-result.txt').write_text('1')
        if scenario in ('registration-failure','rollback-failure','rollback-unregister-failure',
                        'legacy-registration-failure','legacy-rollback-failure'):
            (stage/'register-result.txt').write_text('1')
        if scenario=='rollback-failure':(stage/'restore-result.txt').write_text('1')
        if scenario=='rollback-unregister-failure':(stage/'unregister-result.txt').write_text('1')
        if scenario.startswith('legacy-'):(stage/'legacy-profile-result.txt').write_text('0')
        if scenario=='legacy-rollback-failure':(stage/'unregister-result.txt').write_text('1')
        if scenario=='retire-failure':
            (stage/'retire-result.txt').write_text('1')
            # A failed TSF removal leaves the previous COM class registered.
            # Its target and repair files must remain available, byte-for-byte.
            for folder in (stage,old):
                (folder/'YANVY-TSF.dll').write_bytes(b'synthetic COM target; never loaded')
            previous_files={p.name:p.read_bytes() for p in old.iterdir()}
        repairing=scenario.startswith('repair-')
        if repairing:
            (stage/'YANVY-TSF.dll').write_bytes(b'synthetic locked COM target; never loaded')
            for path in stage.iterdir():shutil.copy2(path,new/path.name)
            (new/'installation.ini').write_text('[paths]\ndata_root='+str(root/'previous data')+'\n[unknown]\nkeep=old-data-pointer\n',encoding='utf-16')
            (new/'settings.ini').write_text('[display]\nfont_size=23\ntheme=2\nunknown=preserve\n[input]\nschema=0\n')
            (new/'keep.txt').write_text('unknown same-version file must survive')
            if scenario!='repair-missing-uninstaller':(new/'Uninstall-core.exe').write_bytes(b'old generated uninstall bytes; never execute')
            if scenario=='repair-register-failure':(new/'repair-register-result.txt').write_text('1')
            repair_before={p.name:p.read_bytes() for p in new.iterdir()}
        (root/'stage-version.nsh').write_text('!define YANVY_VERSION "0.1.0-rc.1"\n!define YANVY_WINDOWS_VERSION "0.1.0.3"\n')
        (root/'stage-uninstall.nsh').write_text('\n'.join('!insertmacro RemovePackageFile "$INSTDIR\\'+p.name+'"' for p in stage.iterdir())+'\n')
        source=(ROOT/'platforms/windows/installer/yanvy.nsi').read_text(encoding='utf-8-sig')
        assert PRODUCT_KEY in source
        source=source.replace(PRODUCT_KEY+'-dev',key_path+'-legacy').replace(PRODUCT_KEY,key_path).replace(' HKLM ',' HKCU ')
        source=source.replace('$SMPROGRAMS',str(root/'shortcuts'))
        runtime='$PROGRAMFILES64\\YANVY\\${YANVY_RUNTIME_DIRECTORY}'
        assert source.count(runtime)==2
        source=source.replace(runtime,str(new))
        icon=str(ROOT/'assets/brand/yanvy.ico')
        source=source.replace('..\\..\\..\\assets\\brand\\yanvy.ico',icon)
        if scenario in ('metadata-failure','repair-metadata-failure'):
            point='; TEST_POINT_AFTER_INSTALL_METADATA'
            assert source.count(point)==1
            source=source.replace(point,'SetErrors ; injected metadata failure after real INI writes')
        script=root/'transaction.nsi';script.write_text(source,encoding='utf-8-sig')
        assert PRODUCT_KEY not in source and ' HKLM ' not in source and '$SMPROGRAMS' not in source and '$PROGRAMFILES64' not in source
        installer=root/'transaction.exe'
        subprocess.run([str(a.makensis),'/V2',f'/DSTAGE={stage}',f'/DOUTPUT={installer}',str(script)],check=True,timeout=30)
        if scenario!='rollback-unregister-failure':
            with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER,previous_key_path,0,winreg.KEY_WRITE|winreg.KEY_WOW64_64KEY) as key:
                winreg.SetValueEx(key,'InstallLocation',0,winreg.REG_SZ,str(new if repairing else old));winreg.SetValueEx(key,'DisplayVersion',0,winreg.REG_SZ,'0.1.0-rc.1' if repairing else 'fixture-old')
        env=dict(os.environ,YANVY_SETUP_TEMP_READY='1',YANVY_PREVIOUS_CAN_CLEAN='1',TEMP=str(a.temp_dir.resolve()),TMP=str(a.temp_dir.resolve()))
        env['YANVY_DATA_LOCATION']=str(root/('词库 📝' if scenario=='unicode-success' else 'new data'))
        env['YANVY_REPAIR_VERIFIED']='1' if repairing and scenario!='repair-without-verification' else '0'
        if repairing:
            env['YANVY_SETUP_SCHEMA']='1'
            env['YANVY_DATA_LOCATION']=str(root/('词库 📝' if scenario=='repair-relocate' else 'new data' if scenario=='repair-metadata-failure' else 'previous data'))
        elif scenario=='metadata-failure':
            env['YANVY_SETUP_SCHEMA']='1'
            env['YANVY_DATA_LOCATION']=str(root/'new data')
        # Match the native launcher: NSIS requires /D= last and unquoted,
        # including when the selected directory contains spaces.
        install_command=subprocess.list2cmdline([str(installer)])+' /S /D='+str(root/'forbidden target' if scenario=='wrong-runtime-target' else new)
        locked=None
        if scenario=='repair-locked-dll':
            api=ctypes.windll.kernel32
            api.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p]
            api.CreateFileW.restype=ctypes.c_void_p
            api.CloseHandle.argtypes=[ctypes.c_void_p]
            locked=api.CreateFileW(str(new/'YANVY-TSF.dll'),0x80000000,1,None,3,0,None)
            assert locked not in (None,ctypes.c_void_p(-1).value)
        try:result=subprocess.run(install_command,env=env,timeout=90)
        finally:
            if locked is not None:api.CloseHandle(locked)
        expected=11 if scenario=='repair-without-verification' else 23 if scenario=='x86-check-failure' else 0xA1260001 if scenario=='check-failure' else 0xC000001D if scenario=='check-crash' else 30 if scenario in ('registration-failure','legacy-registration-failure','metadata-failure') else 31 if scenario.startswith('rollback-') or scenario in ('legacy-rollback-failure','repair-register-failure','repair-metadata-failure') else 33 if scenario in ('unsafe-previous','retire-failure','settings-entries-warning') else 41 if scenario=='wrong-runtime-target' else 0
        assert result.returncode==expected,(scenario,result.returncode)
        old_trace=(old/'fixture-trace.txt').read_text() if (old/'fixture-trace.txt').exists() else ''
        assert not old_trace,(scenario,'old executable was invoked')
        if repairing:
            assert read_key('InstallLocation')==str(new)
            assert read_key('DisplayVersion')=='0.1.0-rc.1'
            if scenario=='repair-without-verification':
                assert {p.name:p.read_bytes() for p in new.iterdir()}==repair_before
            else:
                trace=(new/'fixture-trace.txt').read_text()
                assert trace=='repair-register\n'+('' if expected==31 else 'retire\n'),trace
                if expected==31:
                    assert {p.name:p.read_bytes() for p in new.iterdir() if p.name!='fixture-trace.txt'}==repair_before, 'repair failure changed existing runtime or metadata'
                else:
                    for name,content in repair_before.items():
                        if name not in ('installation.ini','settings.ini','Uninstall-core.exe'):
                            assert (new/name).read_bytes()==content,name
                    data=ctypes.create_unicode_buffer(32768)
                    read_ini('paths','data_root','',data,len(data),str(new/'installation.ini'))
                    assert data.value==env['YANVY_DATA_LOCATION'],data.value
                    assert 'keep=old-data-pointer' in (new/'installation.ini').read_text(encoding='utf-16')
                    assert 'unknown=preserve' in (new/'settings.ini').read_text()
                    assert (new/'Uninstall-core.exe').read_bytes()[:2]==b'MZ'
        elif scenario=='wrong-runtime-target':
            assert not new.exists() and not (root/'forbidden target').exists()
            assert read_key('InstallLocation')==str(old)
        elif scenario in ('x86-check-failure','check-failure','check-crash'):
            assert not old_trace and read_key('InstallLocation')==str(old)
            assert (old/'YANVY-Setup.exe').exists() and (old/'Uninstall.exe').exists()
            assert not (new/'YANVY-Setup.exe').exists()
        elif scenario in ('registration-failure','legacy-registration-failure','metadata-failure'):
            assert read_key('InstallLocation',previous_key_path)==str(old)
            assert (old/'YANVY-Setup.exe').exists() and (old/'Uninstall.exe').exists()
            assert read_key('DisplayVersion',previous_key_path)=='fixture-old'
            assert (new/'fixture-trace.txt').read_text()=='check\nregister\nunregister\n'+('restore\n' if scenario in ('registration-failure','metadata-failure') else '')
            if scenario=='metadata-failure':assert not (new/'settings.ini').exists() and not (new/'installation.ini').exists()
        elif scenario.startswith('rollback-') or scenario=='legacy-rollback-failure':
            assert (new/'YANVY-Setup.exe').exists() and (new/'Uninstall-core.exe').exists()
            assert (new/'fixture-trace.txt').read_text()=='check\nregister\nunregister\n'+('restore\n' if scenario=='rollback-failure' else '')
            if scenario=='rollback-failure':
                assert read_key('InstallLocation')==str(old)
        elif scenario=='unsafe-previous':
            assert read_key('InstallLocation')==str(new) and (old/'YANVY-Setup.exe').exists()
            assert (new/'fixture-trace.txt').read_text()=='check\nregister\nretire\n'
        elif scenario=='retire-failure':
            assert read_key('InstallLocation')==str(new) and (new/'YANVY-TSF.dll').exists()
            assert (new/'fixture-trace.txt').read_text()=='check\nregister\nretire\n'
            assert {p.name:p.read_bytes() for p in old.iterdir()}==previous_files, 'retirement failure removed files still referenced by the previous registration'
        else:
            assert not old_trace and read_key('InstallLocation')==str(new)
            if scenario=='legacy-key-success':
                try:read_key('InstallLocation',previous_key_path)
                except FileNotFoundError:pass
                else:raise AssertionError('old uninstall key survived a successful upgrade')
            assert (new/'fixture-trace.txt').read_text()=='check\nregister\nretire\n'
            if scenario=='unicode-success':
                data=ctypes.create_unicode_buffer(32768)
                read_ini('paths','data_root','',data,len(data),str(new/'installation.ini'))
                assert data.value==env['YANVY_DATA_LOCATION'],data.value
            assert not (old/'YANVY-Setup.exe').exists() and not (old/'Uninstall.exe').exists()
            assert (old/'keep.txt').read_text()=='unrelated old file must survive'
            # Preferences migrate in the normal-user UI, never in this admin
            # payload. An arbitrary settings file remains user-owned.
            assert not (new/'settings.ini').exists()
            if scenario!='reinstall-without-reboot':
                (new/'settings.ini').write_text('[display]\nfont_size=19\n',encoding='ascii')
                (new/'keep.txt').write_text('must survive exact-file removal')
            # The real machine worker executes a protected copy. Running the
            # fixture in place would lock the very file this test removes.
            uninstaller=root/'uninstall-fixture-copy.exe'
            shutil.copy2(new/'Uninstall-core.exe',uninstaller)
            command=subprocess.list2cmdline([str(uninstaller)])+' /S _?='+str(new)
            if scenario=='uninstall-failure':
                (new/'unregister-result.txt').write_text('1')
                failed=subprocess.run(command,env=env,timeout=30)
                assert failed.returncode==30
                assert (new/'YANVY-Setup.exe').exists() and read_key('InstallLocation')==str(new)
                assert (new/'fixture-trace.txt').read_text()=='check\nregister\nretire\nunregister\n'
                (new/'unregister-result.txt').unlink()
            held=None
            if scenario=='uninstall-locked-file':
                # A package file held without delete sharing (scanner/indexer)
                # can be neither deleted nor renamed. Uninstall retries, then
                # queues it for restart; without the right to queue (ordinary
                # fixture run) it must report a cleanup warning, never success.
                held=open(new/'TESTING.txt','rb')
            try:removed=subprocess.run(command,env=env,timeout=60)
            finally:
                if held:held.close()
            if held:
                expected=3010 if ctypes.windll.shell32.IsUserAnAdmin() else 33
                assert removed.returncode==expected,(scenario,removed.returncode)
                assert (new/'TESTING.txt').exists() and not (new/'YANVY-Server.exe').exists()
                if expected==3010:cancel_pending_delete(new)
            else:assert removed.returncode in (0,3010),(scenario,removed.returncode)
            for _ in range(50):
                if not (new/'YANVY-Setup.exe').exists():break
                time.sleep(.1)
            trace=new/'fixture-trace.txt'
            assert trace.read_text()=='check\nregister\nretire\n'+('unregister\n' if scenario=='uninstall-failure' else '')+'unregister\nstop\n'
            if scenario=='reinstall-without-reboot':
                trace.unlink()
                assert not any(new.iterdir()), 'uninstall left non-fixture files in the runtime'
                retry=subprocess.run(install_command,env=env,timeout=90)
                assert retry.returncode==0 and (new/'YANVY-Setup.exe').is_file(),('reinstall',retry.returncode)
                again=subprocess.run(command,env=env,timeout=30)
                assert again.returncode in (0,3010),(scenario,again.returncode)
            else:
                assert (new/'keep.txt').read_text()=='must survive exact-file removal'
                assert (new/'settings.ini').exists() and not (new/'YANVY-Setup.exe').exists()
            try:read_key('InstallLocation')
            except FileNotFoundError:pass
            else:raise AssertionError('fixture uninstall key was not removed')
        assert (old/'settings.ini').read_text().endswith('unknown=preserve-only-in-old\n')
        for path in {key_path,previous_key_path}:
            try:winreg.DeleteKeyEx(winreg.HKEY_CURRENT_USER,path,winreg.KEY_WOW64_64KEY)
            except FileNotFoundError:pass
        print(scenario+': PASS (isolated callback/registry fixture)')
    print('Fixture evidence retained at '+str(base))

if __name__=='__main__':main()
