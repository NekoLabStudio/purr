export const passkeyScript = `
async function ceremony(kind,ticket='',approval='') {
	async function post(data) {
		const res=await fetch('/portal/key',{method:'POST',body:new URLSearchParams({kind,...data})});
		const value=await res.json();
		if(!res.ok) throw Error(value.message);
		return value;
	}
	if(!window.PublicKeyCredential?.parseRequestOptionsFromJSON) throw Error('Use a recent browser with passkey support on HTTPS or localhost.');
	const {id,options}=await post({ticket,approval});
	const credential=kind==='login'||kind.startsWith('confirm-')
		? await navigator.credentials.get({publicKey:PublicKeyCredential.parseRequestOptionsFromJSON(options)})
		: await navigator.credentials.create({publicKey:PublicKeyCredential.parseCreationOptionsFromJSON(options)});
	return post({ticket:id,response:JSON.stringify(credential.toJSON())});
}
document.querySelectorAll('[data-key]').forEach(button=>button.onclick=async()=>{
	const kind=button.dataset.key, message=button.nextElementSibling;
	button.disabled=true;
	try {
		const approval=kind==='backup' ? (await ceremony('confirm-add')).approval : '';
		const result=await ceremony(kind,button.dataset.ticket,approval);
		location.assign(result.next);
	} catch(error) { message.textContent=error.message; }
	finally {button.disabled=false}
});
document.querySelectorAll('form').forEach(form=>{
	const section=form.getAttribute('action').split('/').pop();
	if(!['team','integrations','passkeys'].includes(section) &&
		!(section==='backups' && form.elements.namedItem('action')?.value==='key')) return;
	form.onsubmit=async event=>{
		event.preventDefault();
		const button=form.querySelector('button');
		button.disabled=true;
		try {
			const result=await ceremony('confirm-'+section);
			const field=document.createElement('input');
			field.type='hidden'; field.name='approval'; field.value=result.approval;
			form.append(field);
			HTMLFormElement.prototype.submit.call(form);
			field.remove();
		} catch(error) { window.alert(error.message); }
		finally {button.disabled=false}
	};
});`;
