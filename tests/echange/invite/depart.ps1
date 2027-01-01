# Premier demarrage de la machine d'essai : signature de test, puis l'agent a chaque demarrage. ASCII seulement.
bcdedit.exe /set testsigning on
Set-Service wuauserv -StartupType Disabled
bcdedit.exe /set '{current}' recoveryenabled no
bcdedit.exe /set '{current}' bootstatuspolicy ignoreallfailures
schtasks.exe /create /tn echange /sc onstart /ru SYSTEM /rl HIGHEST /tr 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\echange\agent.ps1'
Restart-Computer -Force
