"""Classicus uninstaller, run as the logged-in user: remove the Classic login item and menu bar item."""
from Foundation import NSUserDefaults
d = NSUserDefaults.standardUserDefaults()

def drop(domain, key, hit):
    dom = d.persistentDomainForName_(domain)
    if not dom or not dom.objectForKey_(key): return
    old = dom.objectForKey_(key); new = [i for i in old if not hit(i)]
    if len(new) == len(old): return
    dom = dom.mutableCopy(); dom.setObject_forKey_(new, key)
    d.setPersistentDomain_forName_(dom, domain)

drop('loginwindow', 'AutoLaunchedApplicationDictionary', lambda i: 'Classic Startup.app' in (i.objectForKey_('Path') or '') or 'Classicus.app' in (i.objectForKey_('Path') or ''))
drop('com.apple.systemuiserver', 'menuExtras', lambda i: i.endswith('/Classic.menu'))
d.synchronize()
