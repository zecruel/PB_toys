/* Integração com selecionador_iec61850_formatado.html.
 * Inserir este script APÓS o script principal, antes de </body>.
 * Usa a função buildOutput() exposta como window.iec61850BuildOutput.
 */
(() => {
    'use strict';

    const exportButton = document.getElementById('export');
    if (!exportButton) return;

    const sendButton = document.createElement('button');
    sendButton.id = 'sendServer';
    sendButton.type = 'button';
    sendButton.className = 'primary';
    sendButton.textContent = 'Enviar ao servidor';
    exportButton.insertAdjacentElement('afterend', sendButton);

    sendButton.addEventListener('click', async () => {
        const status = document.getElementById('status');
        if (typeof window.iec61850BuildOutput !== 'function') {
            status.textContent = 'Integração incompleta: exponha buildOutput() no script principal.';
            return;
        }

        const payload = window.iec61850BuildOutput();
        if (!Array.isArray(payload) || payload.length === 0) {
            status.textContent = 'Selecione pelo menos uma mensagem antes de enviar.';
            return;
        }

        sendButton.disabled = true;
        status.textContent = 'Enviando configuração ao servidor...';

        try {
            const response = await fetch('/api/salvar_iec61850.lua', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload),
                cache: 'no-store'
            });
            const text = await response.text();
            let result;
            try { result = JSON.parse(text); } catch { result = { error: text }; }
            if (!response.ok || !result.ok) {
                throw new Error(result.error || `HTTP ${response.status}`);
            }
            status.textContent = `Configuração salva no servidor: ${result.file}`;
        } catch (error) {
            status.textContent = `Falha ao enviar: ${error.message}`;
        } finally {
            sendButton.disabled = false;
        }
    });
})();
