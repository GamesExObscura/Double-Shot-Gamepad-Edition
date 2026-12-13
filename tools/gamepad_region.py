# SPDX-License-Identifier: MIT
"""Installer-only C5 radio-region configuration over its existing USB protocol."""
import secrets,struct,time,zlib

COUNTRIES=(('US','United States'),('CA','Canada'),('GB','United Kingdom'),('IE','Ireland'),('AU','Australia'),('AT','Austria'),('BE','Belgium'),('BG','Bulgaria'),('BR','Brazil'),('CN','China'),('HR','Croatia'),('CY','Cyprus'),('CZ','Czechia'),('DK','Denmark'),('EE','Estonia'),('FI','Finland'),('FR','France'),('DE','Germany'),('GR','Greece'),('HK','Hong Kong'),('HU','Hungary'),('IS','Iceland'),('IN','India'),('IT','Italy'),('JP','Japan'),('KR','South Korea'),('LV','Latvia'),('LI','Liechtenstein'),('LT','Lithuania'),('LU','Luxembourg'),('MT','Malta'),('MX','Mexico'),('NL','Netherlands'),('NZ','New Zealand'),('NO','Norway'),('PL','Poland'),('PT','Portugal'),('RO','Romania'),('SK','Slovakia'),('SI','Slovenia'),('ES','Spain'),('SE','Sweden'),('CH','Switzerland'),('TW','Taiwan'))
CODES=dict(COUNTRIES)

class Decoder:
    def __init__(self):self.data=bytearray()
    def feed(self,data):
        self.data.extend(data);result=[]
        if len(self.data)>16384:self.data=self.data[-8192:]
        while True:
            at=self.data.find(b'TVB1')
            if at<0:
                if len(self.data)>3:del self.data[:-3]
                return result
            if at:del self.data[:at]
            if len(self.data)<20:return result
            n=struct.unpack_from('<I',self.data,12)[0]
            if n>4096 or any(self.data[5:8]):del self.data[0];continue
            if len(self.data)<20+n:return result
            kind=self.data[4];seq=struct.unpack_from('<I',self.data,8)[0];crc=struct.unpack_from('<I',self.data,16)[0]
            body=bytes(self.data[20:20+n]);del self.data[:20+n]
            if zlib.crc32(body)==crc:result.append((kind,seq,body))

def parse_reply(body):
    if len(body)!=8 or body[0]!=1 or body[1]>3 or body[4]>1 or any(body[5:]):raise RuntimeError('Invalid C5 region response')
    cc=body[2:4].decode('ascii')
    if cc not in CODES:raise RuntimeError('Unsupported saved C5 region')
    if body[1]>=2:raise RuntimeError('C5 rejected region request (status %d)'%body[1])
    return {'country':cc,'configured':bool(body[4]),'restarting':body[1]==1}

def exchange(port,country=None,timeout=12,serial_factory=None):
    if country is not None and country not in CODES:raise ValueError('Unsupported country: '+str(country))
    if serial_factory is None:
        from serial import Serial
        serial_factory=Serial
    deadline=time.monotonic()+timeout;connection=None
    while time.monotonic()<deadline:
        try:
            connection=serial_factory(port=None,baudrate=115200,timeout=.1,write_timeout=2)
            connection.port=port;connection.dtr=False;connection.rts=False;connection.open();break
        except OSError:
            if connection:connection.close()
            connection=None;time.sleep(.15)
    if connection is None:raise RuntimeError('Cannot open '+port+'. Close private emulators and DoubleShot, then retry the installer.')
    seq=secrets.randbits(32) or 1;body=bytes([1,int(country is not None)])+(country.encode('ascii') if country else b'\0\0')+b'DSRG'
    wire=b'TVU1'+bytes([11,0,0,0])+struct.pack('<III',seq,len(body),zlib.crc32(body))+body
    decoder=Decoder()
    with connection:
        if connection.write(wire)!=len(wire):raise RuntimeError('Incomplete C5 region request')
        while time.monotonic()<deadline:
            for kind,reply_seq,payload in decoder.feed(connection.read(2048)):
                if kind==0x19 and reply_seq==seq:return parse_reply(payload)
    raise RuntimeError('The C5 did not confirm its region. Run this firmware installer again; pairing is retained.')

def query(port):return exchange(port)

def set_country(port,country):
    ack=exchange(port,country)
    if ack['country']!=country or not ack['configured']:raise RuntimeError('C5 saved a different region')
    if ack['restarting']:time.sleep(1)
    # Confirm the persisted setting after the radio/adapter restart.
    check=query(port)
    if check['country']!=country or not check['configured'] or check['restarting']:raise RuntimeError('C5 region readback failed')
    return check

def select_country(ask=input):
    print('Install Gamepad firmware based on your location')
    for i,(code,name) in enumerate(COUNTRIES,1):print('  %2d. %s (%s)'%(i,name,code))
    while True:
        value=ask('Country number or two-letter code: ').strip().upper()
        if value in CODES:return value
        if value.isdigit() and 1<=int(value)<=len(COUNTRIES):return COUNTRIES[int(value)-1][0]
        print('Choose a listed country. Close this installer to cancel.')

def configure(port,requested=None,ask=input,query_fn=query,set_fn=set_country):
    if requested is not None and requested not in CODES:raise ValueError('Unsupported country: '+requested)
    saved=query_fn(port)
    if requested is None and saved['configured'] and not saved['restarting']:
        print('Keeping saved country: %s (%s).'% (CODES[saved['country']],saved['country']))
        return dict(saved,changed=False,prompted=False)
    country=requested or select_country(ask)
    if saved['configured'] and saved['country']==country and not saved['restarting']:
        return dict(saved,changed=False,prompted=False)
    result=set_fn(port,country)
    return dict(result,changed=True,prompted=requested is None)
