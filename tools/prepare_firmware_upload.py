# SPDX-License-Identifier: GPL-3.0-only
"""Stamp an unsigned C5 application for one upload, preserving segment layout.

Uses the ESP-IDF esp_app_desc_t.version field; regenerates ESP XOR and SHA256.
No bootloader, partitions or NVS data are generated or modified here.
"""
import hashlib,io,json,struct,uuid
from pathlib import Path
from esptool.bin_image import ESP32C5FirmwareImage

def verify(data):
    image=ESP32C5FirmwareImage(io.BytesIO(data))
    image.verify()
    if image.chip_id!=23 or image.checksum!=image.calculate_checksum():
        raise ValueError('Wrong chip or invalid application checksum')
    if not image.append_digest or image.stored_digest!=image.calc_digest:
        raise ValueError('Application SHA256 is missing or invalid')
    if len(data)!=image.data_length+32:
        raise ValueError('Signed/padded images are not supported by this private upload helper')
    return image

def prepare(source,destination):
    original=Path(source).read_bytes();image=verify(original);data=bytearray(original)
    if data[0]!=0xe9 or struct.unpack_from('<I',data,32)[0]!=0xabcd5432:
        raise ValueError('ESP-IDF application descriptor not at expected first-segment location')
    token='DSGP1-'+uuid.uuid4().hex[:25]
    data[48:80]=token.encode('ascii').ljust(32,b'\0')
    pos=24;checksum=0xef
    for _ in range(data[1]):
        _,length=struct.unpack_from('<II',data,pos);pos+=8
        if pos+length>len(data):raise ValueError('Invalid segment length')
        for byte in data[pos:pos+length]:checksum^=byte
        pos+=length
    checksum_pos=pos|15
    if checksum_pos+1!=image.data_length:raise ValueError('Unexpected checksum offset')
    data[checksum_pos]=checksum
    data[checksum_pos+1:checksum_pos+33]=hashlib.sha256(data[:checksum_pos+1]).digest()
    after=verify(bytes(data))
    # Only the app-version field, XOR byte and image digest may change.
    allowed=set(range(48,80))|{checksum_pos}|set(range(checksum_pos+1,checksum_pos+33))
    if any(a!=b and i not in allowed for i,(a,b) in enumerate(zip(original,data))):
        raise ValueError('Unexpected application modification')
    if len(original)!=len(data) or len(image.segments)!=len(after.segments):raise ValueError('Image layout changed')
    Path(destination).write_bytes(data)
    proof={'UploadId':token,'SHA256':hashlib.sha256(data).hexdigest(),'BaseSHA256':hashlib.sha256(original).hexdigest(),'ChecksumVerified':True,'DigestVerified':True,'LayoutPreserved':True}
    Path(str(destination)+'.json').write_text(json.dumps(proof,indent=2))
    return proof

if __name__=='__main__':
    import sys
    print(json.dumps(prepare(sys.argv[1],sys.argv[2])))
