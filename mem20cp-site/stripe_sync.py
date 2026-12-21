#!/usr/bin/env python3
"""Build Stripe manifest from catalog.json; optionally apply mapping back.
Private mapping (product/price/link IDs) stays OUT of the public catalog:
only buy_url is written into catalog.json. Mapping file: stripe-catalog-private.json
(gitignored by convention — do not commit; it contains no secrets, only IDs).
"""
import json, re, sys, pathlib
HERE = pathlib.Path(__file__).parent

def slugify(s):
    return re.sub(r'[^a-z0-9]+', '-', s.lower()).strip('-')[:60]

def manifest(cat):
    items, seen = [], set()
    for p in cat['store']['products']:
        if p['category'] in ('adults-only', 'adults-comics', 'adults-cartoons'):
            continue  # Stripe prohibits paraphernalia/adult: never sync adults 21+ to Stripe
        sku = 'MCP-' + p['category'].upper().replace('-', '')[:12] + '-' + slugify(p['name']).upper()
        assert sku not in seen, sku; seen.add(sku)
        items.append({'sku': sku, 'name': p['name'], 'price_cents': round(p['price']*100),
                      'description': (p.get('blurb','') + ' Made to order at creative.mem20.com — ships in 7–14 days. '
                                      'produced after order; ships in 7–14 days. Shipping calculated at checkout.'),
                      'category': p['category'], 'image': p.get('image'), 'ref': ('product', p['name'])})
        for i, v in enumerate(p.get('variants', []), 1):
            vsku = f'{sku}-V{i}'
            assert vsku not in seen, vsku; seen.add(vsku)
            items.append({'sku': vsku, 'name': v['label'],
                          'price_cents': round(v['price']*100),
                          'description': ((v.get('design','') + ' ' + v.get('material','')).strip()
                                          + ' Made to order at creative.mem20.com — produced after order and shipped in 7–14 days.')[:500],
                          'category': p['category'], 'image': p.get('image'),
                          'ref': ('variant', p['name'], i-1)})
    variants = cat['store']['figurine_variants']
    for f in cat['store']['figurines']:
        for letter, v in zip('abc', variants):
            sku = f"MCP-FIG-{f['slug'].upper()}{'-SET' if f.get('set_price') else ''}-{letter.upper()}"
            assert sku not in seen, sku; seen.add(sku)
            h = '14-inch building' if f['kind'] == 'building' else '6-1/2-inch figure'
            # Sets priced as sets: trio $45 for all three (Jesse Dec 20 23:26),
            # never single-figure price for a multi-figure set.
            price = f.get('set_price', v['price'])
            items.append({'sku': sku,
                          'name': f"{f['name']} — {v['name']} {v['pose']} ({h})",
                          'price_cents': round(price*100),
                          'description': (f"{h} from {f['comic_title']}, {v['name'].lower()} {v['pose']}. "
                                          'Made to order at creative.mem20.com — produced after order and shipped in 7–14 days.'),
                          'category': 'figurines',
                          'image': 'https://creative.mem20.com' + f['poses'][letter],
                          'ref': ('figurine', f['slug'], letter)})
    # Subscriptions (Jesse Dec 21, 2026 00:20): recurring monthly/yearly
    # per comic + All Comics bundle. Scope travels in Stripe metadata so
    # the premium origin can verify access against the live subscription.
    for plan in cat['store'].get('subscriptions', {}).get('plans', []):
        for term, interval in (('monthly', 'month'), ('yearly', 'year')):
            sku = plan[term]['sku']
            assert sku not in seen, sku; seen.add(sku)
            items.append({'sku': sku,
                          'name': f"{plan['title']} subscription — {term}",
                          'price_cents': round(plan[f'{term}_price'] * 100),
                          'description': (f"{plan['title']} comic subscription, billed {term}. "
                                          'Unlocks premium issues, specials and multi-voice '
                                          'audiobooks at creative.mem20.com while active. '
                                          'Cancel anytime; access runs to the end of the paid period.'),
                          'category': 'subscriptions',
                          'image': 'https://creative.mem20.com' + plan['cover'],
                          'recurring': interval, 'scope': plan['scope'],
                          'ref': ('subscription', plan['slug'], term)})
    return items

if __name__ == '__main__':
    cat = json.load(open(HERE/'catalog.json'))
    items = manifest(cat)
    if sys.argv[1:] and sys.argv[1] == 'apply':
        mapping = json.load(open(sys.argv[2]))
        by_sku = {m['sku']: m for m in mapping}
        n = 0
        for it in items:
            m = by_sku.get(it['sku'])
            if not m or it['price_cents'] <= 0: continue  # free items: no checkout
            if it['ref'][0] == 'variant':
                for p in cat['store']['products']:
                    if p['name'] == it['ref'][1]:
                        p['variants'][it['ref'][2]]['buy_url'] = m['payment_link']
                        p['variants'][it['ref'][2]]['sku'] = it['sku']; n += 1
            elif it['ref'][0] == 'product':
                for p in cat['store']['products']:
                    if p['name'] == it['ref'][1]:
                        p['buy_url'] = m['payment_link']; p['sku'] = it['sku']; n += 1
            elif it['ref'][0] == 'subscription':
                for plan in cat['store'].get('subscriptions', {}).get('plans', []):
                    if plan['slug'] == it['ref'][1]:
                        plan[it['ref'][2]]['buy_url'] = m['payment_link']
                        plan[it['ref'][2]]['sku'] = it['sku']; n += 1
            else:
                for f in cat['store']['figurines']:
                    if f['slug'] == it['ref'][1]:
                        f.setdefault('buy_urls', {})[it['ref'][2]] = m['payment_link']
                        f.setdefault('skus', {})[it['ref'][2]] = it['sku']; n += 1
        json.dump(cat, open(HERE/'catalog.json','w'), indent=2, ensure_ascii=False)
        print(f'applied {n}/{len(items)} buy_urls')
    else:
        out = [{k: v for k, v in it.items() if k != 'ref'} for it in items]
        json.dump(out, open(sys.argv[1] if len(sys.argv) > 1 else '/tmp/stripe-manifest.json','w'), indent=1)
        print(len(out), 'SKUs')
