import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import { splitCnCityQuery, searchCitiesOffline } from '../companion-manager.mjs';

describe('city search compound Chinese query parsing (#STUDIO-07)', () => {
  it('splits province/city/district cleanly', () => {
    assert.deepEqual(splitCnCityQuery('北京市海淀区'), { prov: '', adm: '北京', loc: '海淀区' });
    assert.deepEqual(splitCnCityQuery('浙江省杭州市西湖区'), { prov: '浙江省', adm: '杭州', loc: '西湖区' });
    assert.deepEqual(splitCnCityQuery('杭州市西湖区'), { prov: '', adm: '杭州', loc: '西湖区' });
    assert.deepEqual(splitCnCityQuery('市北区'), { prov: '', adm: '', loc: '市北区' });
    assert.deepEqual(splitCnCityQuery('北京'), { prov: '', adm: '', loc: '北京' });
  });

  it('finds 杭州市西湖区, 北京市海淀区 and 北京 accurately without faking Shanghai', () => {
    const hz = searchCitiesOffline('杭州市西湖区');
    assert.ok(hz.length > 0);
    assert.equal(hz[0].name, '西湖区');
    assert.equal(hz[0].adm2, '杭州');
    assert.equal(hz[0].locId, '101210101');

    const hd = searchCitiesOffline('北京市海淀区');
    assert.ok(hd.length > 0);
    assert.equal(hd[0].adm2, '北京');
    assert.equal(hd[0].name, '海淀区');

    const bj = searchCitiesOffline('北京');
    assert.ok(bj.length > 0);
    assert.equal(bj[0].name, '北京');

    // Never silently fall back to Shanghai/Beijing/Guangzhou/Shenzhen
    assert.deepEqual(searchCitiesOffline('不存在的火星城XYZ'), []);
  });
});
