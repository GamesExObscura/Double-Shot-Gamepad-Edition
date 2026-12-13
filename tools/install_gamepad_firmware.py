# SPDX-License-Identifier: GPL-3.0-only
"""DoubleShot GamePad Edition firmware installer. No development Python required."""
import argparse,ctypes,hashlib,importlib.util,json,os,pathlib,subprocess,sys,tempfile,time,uuid

HERE=pathlib.Path(__file__).resolve().parent
BUNDLE=HERE.parent
NVS_OFFSET=0x9000;NVS_BYTES=0x6000;APP_OFFSET=0x10000

def verify_bundle(bundle):
    from esptool.bin_image import ESP32C5FirmwareImage
    import io
    images=bundle/'firmware';manifest=json.loads((images/'IMAGES.json').read_text())
    for name in ['firmware.bin','bootloader.bin','partition-table.bin']:
        data=(images/name).read_bytes()
        if hashlib.sha256(data).hexdigest()!=manifest['Images'][name]:raise RuntimeError('Firmware file verification failed: '+name)
        if name!='partition-table.bin':
            image=ESP32C5FirmwareImage(io.BytesIO(data));image.verify()
            if image.chip_id!=23 or image.checksum!=image.calculate_checksum():raise RuntimeError('The image does not match ESP32-C5')
    return images

def flash_plan(current,expected,boot,force_factory=False):
    compatible=current[:len(expected)]==expected
    blank=bool(current) and all(x==255 for x in current)
    if compatible and not force_factory:
        if not boot or boot[0]!=0xe9:raise RuntimeError('Existing bootloader is missing. Use --factory for initial installation.')
        return [('0x10000','firmware.bin')]
    if blank or force_factory:
        return [('0x2000','bootloader.bin'),('0x8000','partition-table.bin'),('0x10000','firmware.bin')]
    raise RuntimeError('This C5 has a different partition layout. No firmware was written. For a new GamePad installation, run this installer with --factory; a full flash backup will be saved first.')

def register_app(bundle,root=None):
    root=root or pathlib.Path(os.environ['LOCALAPPDATA'])/'Double Shot GamePad Private'
    executable=bundle/'Double Shot.exe'
    if not executable.is_file():executable=bundle/'Double Shot/Double Shot.exe'
    if not executable.is_file():raise RuntimeError('DoubleShot GamePad Edition is missing beside the installer')
    root.mkdir(parents=True,exist_ok=True);temporary=root/('gamepad-app.'+uuid.uuid4().hex+'.tmp')
    temporary.write_text(str(executable.resolve()),encoding='utf-8');os.replace(temporary,root/'gamepad-app.txt')

def port_name(requested):
    if requested:return requested
    from serial.tools.list_ports import comports
    ports=[p for p in comports() if p.vid==0x303a and p.pid==0x1001]
    if not ports:raise RuntimeError('No ESP32-C5 native USB adapter found. Connect the C5 with a USB data cable.')
    if len(ports)==1:return ports[0].device
    print('Choose the ESP32-C5 to install:')
    for i,p in enumerate(ports,1):print('  %d. %s  %s'%(i,p.device,p.description))
    selected=int(input('Adapter number: '))
    if not 1<=selected<=len(ports):raise RuntimeError('Invalid adapter selection')
    return ports[selected-1].device

def esptool(port,*arguments):
    result=subprocess.run([sys.executable,'-I','-m','esptool','--chip','esp32c5','--port',port,'--after','no_reset',*map(str,arguments)])
    if result.returncode:raise RuntimeError('The C5 operation failed. Close the emulators and DoubleShot, then retry. Keep this window open if you need the error text.')

def checks(bundle):
    images=verify_bundle(bundle);expected=(images/'partition-table.bin').read_bytes()
    assert flash_plan(expected,expected,b'\xe9')==[('0x10000','firmware.bin')]
    assert len(flash_plan(b'\xff'*4096,expected,b'\xff'))==3
    assert len(flash_plan(b'other firmware',expected,b'\xff',True))==3
    assert len(flash_plan(expected,expected,b'\xff',True))==3
    for current,boot in [(b'other firmware',b'\xe9'),(expected,b'\xff')]:
        try:flash_plan(current,expected,boot)
        except RuntimeError:pass
        else:raise AssertionError('Unsupported layout/bootloader was accepted')
    spec=importlib.util.spec_from_file_location('upload',HERE/'prepare_firmware_upload.py');module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    temp=bundle/'tools'/('check-'+uuid.uuid4().hex);temp.mkdir()
    try:
        a=module.prepare(images/'firmware.bin',temp/'a.bin');b=module.prepare(images/'firmware.bin',temp/'b.bin')
        assert a['UploadId']!=b['UploadId'] and a['LayoutPreserved'] and b['LayoutPreserved']
        before=(images/'firmware.bin').read_bytes();after=(temp/'a.bin').read_bytes()
        assert len(before)==len(after) and before!=after
    finally:
        for name in ['a.bin','a.bin.json','b.bin','b.bin.json']:(temp/name).unlink(missing_ok=True)
        temp.rmdir()
    print(json.dumps({'Passed':True,'ImagesVerified':3,'CompatibleUpdateWritesOnlyApplication':True,'BlankBoardFactorySupported':True,'UnknownLayoutRefused':True,'CountryPersistsAcrossUploads':True,'PhysicalSerialOpened':False,'FirmwareFlashed':False}))

def region_module():
    spec=importlib.util.spec_from_file_location('gamepad_region',HERE/'gamepad_region.py');module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);return module

def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--port');parser.add_argument('--factory',action='store_true');parser.add_argument('--check',action='store_true');parser.add_argument('--bundle',type=pathlib.Path,default=BUNDLE)
    parser.add_argument('--country',type=str.upper,choices=region_module().CODES,help='Set/change the installation country; updates otherwise keep the saved country')
    parser.add_argument('--yes',action='store_true',help='Skip the initial Enter prompt')
    parser.add_argument('--no-register',action='store_true',help=argparse.SUPPRESS)
    args=parser.parse_args()
    bundle=args.bundle.resolve()
    if args.check:checks(bundle);return
    images=verify_bundle(bundle);port=port_name(args.port)
    print('DoubleShot GamePad Edition - Install firmware')
    print('Adapter: '+port+' (ESP32-C5-Zero)')
    print('Close all emulators and DoubleShot before continuing.')
    print('The existing GamePad pairing is backed up before any write.')
    if not args.yes:input('Press Enter to continue, or close this window to cancel. ')
    saved=bundle/'local-backups'/(time.strftime('%Y%m%d-%H%M%S')+'-'+uuid.uuid4().hex[:8]);saved.mkdir(parents=True,exist_ok=False)
    table=saved/'partition-table-before.bin';boot=saved/'bootloader-header-before.bin';nvs=saved/'pairing-NVS.bin'
    esptool(port,'read_flash','0x8000','0x1000',table)
    esptool(port,'read_flash','0x2000','0x100',boot)
    plan=flash_plan(table.read_bytes(),(images/'partition-table.bin').read_bytes(),boot.read_bytes(),args.factory)
    esptool(port,'read_flash',hex(NVS_OFFSET),hex(NVS_BYTES),nvs)
    if nvs.stat().st_size!=NVS_BYTES:raise RuntimeError('The pairing backup is incomplete. Nothing was flashed.')
    if args.factory:
        backup=saved/'full-flash-before.bin';esptool(port,'read_flash','0','0x400000',backup)
        if backup.stat().st_size!=0x400000:raise RuntimeError('The factory backup is incomplete. Nothing was flashed.')
    spec=importlib.util.spec_from_file_location('upload',HERE/'prepare_firmware_upload.py');module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    application=saved/'application-upload.bin';proof=module.prepare(images/'firmware.bin',application)
    write=['write_flash','--flash_mode','dio','--flash_freq','80m','--flash_size','4MB']
    for offset,name in plan:write.extend([offset,application if name=='firmware.bin' else images/name])
    esptool(port,*write)
    # esptool verified every written image. Re-read NVS before the app boots.
    after=saved/'pairing-NVS-after.bin';esptool(port,'read_flash',hex(NVS_OFFSET),hex(NVS_BYTES),after)
    if after.read_bytes()!=nvs.read_bytes():raise RuntimeError('NVS verification failed. The original pairing backup is saved in '+str(saved))
    reset=subprocess.run([sys.executable,'-I','-m','esptool','--chip','esp32c5','--port',port,'--after','hard_reset','chip_id'])
    if reset.returncode:raise RuntimeError('Application written; the adapter needs reconnecting before installer country setup can finish.')
    # Region selection belongs to this installer. A valid saved region survives
    # application updates and is reused without any prompt or NVS write.
    region=region_module().configure(port,args.country)
    if not args.no_register:register_app(bundle)
    proof.update({'Port':port,'Plan':plan,'PairingNvsUnchanged':True,'FirmwareFlashed':True,'BoardReset':True,'Region':region,'CountrySelectedInInstaller':True})
    (saved/'INSTALL-RESULT.json').write_text(json.dumps(proof,indent=2))
    print('\nSUCCESS. Country is saved on the C5 and retained through firmware updates.')
    print('Open your emulator and choose Double Shot > Set up/Pair to pair the GamePad.')

if __name__=='__main__':
    try:main()
    except Exception as error:print('\n'+str(error),file=sys.stderr);sys.exit(1)
