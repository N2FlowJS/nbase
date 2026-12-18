(() => {
  'use strict';

  const ROUTES = {
    overview: 'Overview',
    vectors: 'Vectors',
    search: 'Search',
    'batch-search': 'Batch search',
    graph: 'Graph',
    tools: 'Distance & rerank',
    api: 'API explorer',
  };

  function getRouteFromHash() {
    const raw = (window.location.hash || '').replace(/^#/, '').trim();
    return ROUTES[raw] ? raw : 'overview';
  }

  function closeDrawer() {
    const sidebar = document.getElementById('studio-sidebar');
    const backdrop = document.getElementById('mobile-drawer-backdrop');
    if (sidebar) sidebar.classList.remove('drawer-open');
    if (backdrop) backdrop.classList.remove('open');
    document.body.classList.remove('drawer-lock');
  }

  function openDrawer() {
    const sidebar = document.getElementById('studio-sidebar');
    const backdrop = document.getElementById('mobile-drawer-backdrop');
    if (sidebar) sidebar.classList.add('drawer-open');
    if (backdrop) backdrop.classList.add('open');
    document.body.classList.add('drawer-lock');
  }

  function navigate(route, updateHash = true) {
    const target = ROUTES[route] ? route : 'overview';

    // Show only matching page elements
    document.querySelectorAll('.studio-page').forEach((el) => {
      const p = el.getAttribute('data-page');
      el.classList.toggle('page-active', p === target);
    });

    // Update sidebar nav active state
    document.querySelectorAll('.sidebar .nav-item').forEach((a) => {
      const href = (a.getAttribute('href') || '').replace(/^#/, '');
      a.classList.toggle('active', href === target);
    });

    // Update mobile bottom nav active state
    document.querySelectorAll('.mobile-bottom-nav .mbn-item[data-route]').forEach((a) => {
      a.classList.toggle('active', a.getAttribute('data-route') === target);
    });

    // Update breadcrumb title
    const crumb = document.getElementById('page-breadcrumb');
    if (crumb) crumb.textContent = ROUTES[target];

    if (updateHash && window.location.hash !== `#${target}`) {
      history.replaceState(null, '', `#${target}`);
    }

    closeDrawer();
    window.scrollTo({ top: 0, behavior: 'instant' });
  }

  function initRouter() {
    document.body.classList.add('multipage-ready');

    // Intercept sidebar nav links (except #settings which opens the connection modal)
    document.querySelectorAll('.sidebar .nav-item').forEach((a) => {
      const href = (a.getAttribute('href') || '').replace(/^#/, '');
      if (href === 'settings') {
        a.addEventListener('click', () => closeDrawer());
        return;
      }
      if (ROUTES[href]) {
        a.addEventListener(
          'click',
          (e) => {
            e.preventDefault();
            e.stopImmediatePropagation();
            navigate(href, true);
          },
          true
        );
      }
    });

    // Intercept brand click -> Overview
    const brand = document.querySelector('.sidebar .brand');
    if (brand) {
      brand.addEventListener('click', (e) => {
        e.preventDefault();
        navigate('overview', true);
      });
    }

    // Intercept mobile bottom nav links
    document.querySelectorAll('.mobile-bottom-nav .mbn-item[data-route]').forEach((a) => {
      a.addEventListener('click', (e) => {
        e.preventDefault();
        navigate(a.getAttribute('data-route'), true);
      });
    });

    // Intercept buttons with data-scroll pointing to a page (e.g. "Run a search")
    document.querySelectorAll('[data-scroll]').forEach((btn) => {
      const target = btn.getAttribute('data-scroll');
      if (target && ROUTES[target]) {
        btn.addEventListener(
          'click',
          (e) => {
            e.preventDefault();
            e.stopImmediatePropagation();
            navigate(target, true);
          },
          true
        );
      } else if (target === 'settings') {
        btn.addEventListener('click', () => closeDrawer());
      }
    });

    // Mobile drawer toggles
    const menuBtn = document.getElementById('mobile-menu-btn');
    const moreBtn = document.getElementById('mbn-more-btn');
    const backdrop = document.getElementById('mobile-drawer-backdrop');
    if (menuBtn) menuBtn.addEventListener('click', openDrawer);
    if (moreBtn) moreBtn.addEventListener('click', openDrawer);
    if (backdrop) backdrop.addEventListener('click', closeDrawer);
    document.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') closeDrawer();
    });

    window.addEventListener('hashchange', () => navigate(getRouteFromHash(), false));
    window.nbaseNavigate = navigate;

    navigate(getRouteFromHash(), false);
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', initRouter);
  } else {
    initRouter();
  }
})();
