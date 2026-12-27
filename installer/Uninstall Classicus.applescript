if (do shell script "[ -f /Library/Classicus/bin/classicus-setup ] && echo yes || echo no") is "no" then
	display dialog "Classicus isn't installed on this Mac." buttons {"OK"} default button 1 with icon note
	return
end if
display dialog "Remove Classicus and the Classic environment from this Mac?" & return & return & "Your Mac OS 9 System Folder, applications, and documents will remain unmodified. The Finder and the Dock will restart." buttons {"Cancel", "Remove"} default button "Remove" cancel button "Cancel" with icon caution
try
	do shell script "/bin/sh /Library/Classicus/bin/classicus-setup uninstall 2>&1" with administrator privileges
	display dialog "Classicus has been removed." buttons {"OK"} default button 1 with icon note
on error msg number n
	if n is not -128 then display dialog "Classicus could not be removed." & return & return & msg buttons {"OK"} default button 1 with icon stop
end try
