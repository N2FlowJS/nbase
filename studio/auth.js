(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);

  function sanitizeTunnelUrls() {
    const isRemote = /^https?:$/i.test(window.location.protocol) && !/^(localhost|127\.0\.0\.1)$/i.test(window.location.hostname);
    if (!isRemote) return;
    try {
      const savedBase = localStorage.getItem('nbase-studio-url') || '';
      if (/localhost|127\.0\.0\.1/i.test(savedBase)) {
        localStorage.removeItem('nbase-studio-url');
      }
    } catch {}
  }

  sanitizeTunnelUrls();

  function setAuthControlsVisible(visible) {
    const topBtn = $('topbar-account-btn');
    const menuBtn = $('open-account-modal');
    if (topBtn) topBtn.hidden = !visible;
    if (menuBtn) menuBtn.hidden = !visible;
  }

  function setLocked(locked) {
    const screen = $('auth-screen');
    if (screen) screen.hidden = !locked;
    document.body.classList.toggle('auth-locked', locked);
  }

  function updateUserDisplay(info) {
    const uname = info.username || 'Studio user';
    const role = info.role || 'workspace';
    if ($('auth-username')) $('auth-username').textContent = uname;
    if ($('auth-role')) $('auth-role').textContent = role;
    if ($('auth-avatar')) $('auth-avatar').textContent = uname.slice(0, 1).toUpperCase();
    if ($('topbar-user-label')) $('topbar-user-label').textContent = uname;
    if ($('account-modal-user')) $('account-modal-user').textContent = uname;
    if ($('account-modal-role')) {
      $('account-modal-role').textContent = `Role: ${role} · Manage your password or sign out of this session.`;
    }
  }

  async function checkAuth() {
    if (!/^https?:$/i.test(window.location.protocol)) {
      setAuthControlsVisible(false);
      setLocked(false);
      return;
    }
    try {
      const res = await fetch('/auth/me', { credentials: 'include' });
      if (res.status === 404) {
        // Running behind a static/nginx server without auth gateway
        setAuthControlsVisible(false);
        setLocked(false);
        return;
      }
      const data = await res.json();
      if (!data.auth_enabled) {
        setAuthControlsVisible(false);
        updateUserDisplay(data);
        setLocked(false);
      } else if (data.authenticated) {
        setAuthControlsVisible(true);
        updateUserDisplay(data);
        setLocked(false);
      } else {
        setAuthControlsVisible(true);
        setLocked(true);
        setTimeout(() => $('auth-login-user')?.focus(), 50);
      }
    } catch {
      setAuthControlsVisible(false);
      setLocked(false);
    }
  }

  function bindAuthUI() {
    const loginForm = $('auth-login-form');
    const loginErr = $('auth-login-error');
    const loginBtn = $('auth-login-btn');

    if (loginForm) {
      loginForm.addEventListener('submit', async (e) => {
        e.preventDefault();
        if (loginErr) loginErr.hidden = true;
        if (loginBtn) loginBtn.disabled = true;
        try {
          const res = await fetch('/auth/login', {
            method: 'POST',
            credentials: 'include',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              username: ($('auth-login-user')?.value || '').trim(),
              password: $('auth-login-pass')?.value || '',
              remember: Boolean($('auth-remember')?.checked ?? true),
            }),
          });
          const data = await res.json().catch(() => ({}));
          if (!res.ok) {
            throw new Error(data.error || 'Sign in failed');
          }
          updateUserDisplay(data);
          setLocked(false);
          // Reload cleanly so app.js initializes with the active session cookie
          window.location.reload();
        } catch (err) {
          if (loginErr) {
            loginErr.textContent = err.message;
            loginErr.hidden = false;
          }
        } finally {
          if (loginBtn) loginBtn.disabled = false;
        }
      });
    }

    const accModal = $('account-modal');
    const openAcc = () => {
      if (accModal) {
        accModal.classList.add('open');
        accModal.setAttribute('aria-hidden', 'false');
      }
    };
    const closeAcc = () => {
      if (accModal) {
        accModal.classList.remove('open');
        accModal.setAttribute('aria-hidden', 'true');
      }
      if ($('cp-status')) {
        $('cp-status').textContent = '';
        $('cp-status').className = 'connection-test-status';
      }
    };

    $('open-account-modal')?.addEventListener('click', openAcc);
    $('topbar-account-btn')?.addEventListener('click', openAcc);
    $('close-account-modal')?.addEventListener('click', closeAcc);
    accModal?.addEventListener('click', (e) => {
      if (e.target === accModal) closeAcc();
    });

    $('auth-logout-btn')?.addEventListener('click', async () => {
      try {
        await fetch('/auth/logout', { method: 'POST', credentials: 'include' });
      } catch {}
      closeAcc();
      if ($('auth-login-pass')) $('auth-login-pass').value = '';
      setLocked(true);
    });

    const cpForm = $('change-password-form');
    if (cpForm) {
      cpForm.addEventListener('submit', async (e) => {
        e.preventDefault();
        const statusEl = $('cp-status');
        const btn = $('cp-submit');
        if (btn) btn.disabled = true;
        try {
          const res = await fetch('/auth/change-password', {
            method: 'POST',
            credentials: 'include',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              current_password: $('cp-current')?.value || '',
              new_password: $('cp-new')?.value || '',
            }),
          });
          const data = await res.json().catch(() => ({}));
          if (!res.ok) throw new Error(data.error || 'Failed to update password');
          if (statusEl) {
            statusEl.textContent = 'Password updated successfully.';
            statusEl.className = 'connection-test-status success';
          }
          cpForm.reset();
        } catch (err) {
          if (statusEl) {
            statusEl.textContent = err.message;
            statusEl.className = 'connection-test-status error';
          }
        } finally {
          if (btn) btn.disabled = false;
        }
      });
    }
  }

  function init() {
    bindAuthUI();
    checkAuth();
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
