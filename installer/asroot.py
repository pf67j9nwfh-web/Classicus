"""asroot.py script args...: run a shell script as root for Classicus Setup.
AuthorizationExecuteWithPrivileges only gives an effective user ID of 0, which sh drops and Installer doesn't accept."""
import os, sys
os.setuid(0); os.dup2(1, 2)
os.environ['PATH'] = '/usr/bin:/bin:/usr/sbin:/sbin'
os.execv('/bin/sh', ['sh'] + sys.argv[1:])
