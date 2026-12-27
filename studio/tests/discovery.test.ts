import assert from 'node:assert/strict';
import { describe, it } from 'node:test';
import { getActivePhysicalSubnets, parseArpTableText } from '../companion-manager.mjs';

describe('4-tier device discovery helpers (#EXE-01B)', () => {
  it('filters virtual adapters and prioritizes physical private /24 subnets', () => {
    const fake = {
      'VMware Network Adapter VMnet8': [{ family: 'IPv4', internal: false, address: '192.168.41.1' }],
      Tailscale: [{ family: 'IPv4', internal: false, address: '100.90.245.21' }],
      'vEthernet (WSL)': [{ family: 'IPv4', internal: false, address: '172.29.16.1' }],
      WLAN: [{ family: 'IPv4', internal: false, address: '192.168.31.105' }],
      '本地连接* 10': [{ family: 'IPv4', internal: false, address: '192.168.137.1' }],
      以太网: [{ family: 'IPv4', internal: false, address: '10.0.0.8' }],
      Loopback: [{ family: 'IPv4', internal: true, address: '127.0.0.1' }],
    };
    assert.deepEqual(getActivePhysicalSubnets(fake), ['192.168.137', '192.168.31', '10.0.0']);
  });

  it('parses English and Chinese Windows arp -a output and prioritizes Espressif hotspot IP', () => {
    const sample = [
      'Interface: 192.168.137.1 --- 0xc',
      '  Internet Address      Physical Address      Type',
      '  192.168.137.97        44-7b-30-f6-d5-98     dynamic',
      '  192.168.137.255       ff-ff-ff-ff-ff-ff     static',
      '  224.0.0.22            01-00-5e-00-00-16     static',
      '  169.254.12.34         aa-bb-cc-dd-ee-ff     dynamic',
      '接口: 192.168.1.10 --- 0x4',
      '  Internet 地址         物理地址              类型',
      '  192.168.1.25          11-22-33-44-55-66     动态',
      '  8.8.8.8               de-ad-be-ef-00-01     dynamic',
    ].join('\n');

    const { entries, hasHotspotGw } = parseArpTableText(sample);
    assert.equal(hasHotspotGw, true);
    assert.equal(entries.length, 2);
    assert.equal(entries[0].ip, '192.168.137.97');
    assert.equal(entries[0].isEspressif, true);
    assert.equal(entries[1].ip, '192.168.1.25');
    assert.equal(entries[1].isEspressif, false);
  });
});
