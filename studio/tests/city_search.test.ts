import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import { splitCnCityQuery, searchCitiesOffline } from '../companion-manager.mjs';

describe('city search compound Chinese query parsing (#STUDIO-07)', () => {
  it('splits province/city/district cleanly', () => {
    assert.deepEqual(splitCnCityQuery('枣庄市市中区'), { prov: '', adm: '枣庄', loc: '市中区' });
    assert.deepEqual(splitCnCityQuery('山东省枣庄市市中区'), { prov: '山东省', adm: '枣庄', loc: '市中区' });
    assert.deepEqual(splitCnCityQuery('杭州市西湖区'), { prov: '', adm: '杭州', loc: '西湖区' });
    assert.deepEqual(splitCnCityQuery('北京'), { prov: '', adm: '', loc: '北京' });
  });

  it('finds 枣庄市市中区, 杭州市西湖区 and 北京 accurately without faking Shanghai', () => {
    const zz = searchCitiesOffline('枣庄市市中区');
    assert.ok(zz.length > 0);
    assert.equal(zz[0].name, '市中区');
    assert.equal(zz[0].adm2, '枣庄');
    assert.equal(zz[0].locId, '101121402');

    const hz = searchCitiesOffline('杭州市西湖区');
    assert.ok(hz.length > 0);
    assert.equal(hz[0].adm2, '杭州');

    const bj = searchCitiesOffline('北京');
    assert.ok(bj.length > 0);
    assert.equal(bj[0].name, '北京');

    // Never silently fall back to Shanghai/Beijing/Guangzhou/Shenzhen
    assert.deepEqual(searchCitiesOffline('不存在的火星城XYZ'), []);
  });
});
