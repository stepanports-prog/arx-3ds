#!/usr/bin/env python3
"""Arx 3DS package builder — desktop UI shared by Windows, macOS and Linux."""
from collections import deque
from datetime import datetime
import errno
import hashlib
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import traceback
import webbrowser
import tkinter as tk
from tkinter import ttk, filedialog, messagebox

from build_info import PORT_AUTHOR, SUPPORT_URL, port_version
from build_source import BuildCancelled
from discovery import find_games, find_all_cards, game_folder
import engine_build
from game_check import format_report, inspect_game, summary_line
import i18n
import installers
from i18n import (DamagedRuntimeError, EditionError, LocalizedError, Message, SpaceError,
                  render, tr)
from setup_game import HERE, card_skip_reason, create_packages, inspect_card, no_cfw_message

CHECK_DELAY_MS = 600
CARD_POLL_MS = 2000
NO_GAME_TEXT = Message('Choose your game files; they are checked automatically.')
BUILDING_TEXT = Message('Building the engine from source… '
                        '(first build downloads sources and takes 10–20 minutes)')
LOG_LINES = 4000  # kept for the log window; the log file has everything
LOG_LINE_LENGTH = 2000
LOG_REFRESH_MS = 200
INSTALL_POLL_MS = 3000
SETTLE_MS = 250
BACKGROUND = '#f4f5f7'


class App:
    def __init__(self,root):
        self.root=root
        i18n.init_language()
        root.title('Arx 3DS Builder '+port_version(HERE/'runtime'))
        root.configure(bg=BACKGROUND)
        self.messages=queue.Queue();self.busy=False;self.result=None;self.scan_running=False
        self.game=tk.StringVar();self.sd=tk.StringVar();self.output=tk.StringVar(value=str(Path.home()/'Documents'/'Arx 3DS'))
        self.copy=tk.BooleanVar(value=False)
        # The texts that depend on events are kept as messages, to be translated again.
        self.status_message=Message('Looking for your game and Nintendo 3DS SD card…')
        self.detected_message=Message('You can choose folders manually while the search runs.')
        self.check_message=NO_GAME_TEXT;self.check_style='Hint.TLabel'
        self.status=tk.StringVar();self.detected=tk.StringVar()
        self.report=None;self.check_generation=0;self.check_timer=None;self.details_window=None
        self.games=[];self.cards=[];self.cards_seen=None;self.auto_card=None;self.card_scan_running=False
        self.card_records=[]
        self.engine=tk.StringVar(value='included');self.engine_text=tk.StringVar()
        self.needs=engine_build.prerequisites()
        self.cancel=None;self.requirements_window=None;self.log_window=None;self.log_available=False
        self.install_cancel=None;self.install_steps=[];self.install_waiting=None
        self.install_message=None;self.log_file=engine_build.log_path()
        self.log_lines=deque(maxlen=LOG_LINES);self.log_total=0;self.log_lock=threading.Lock()
        self.check_text=tk.StringVar();self.card_text=tk.StringVar()
        style=ttk.Style(root)
        style.theme_use('clam')
        style.configure('TFrame',background=BACKGROUND);style.configure('TLabel',background=BACKGROUND,foreground='#202b3c')
        style.configure('Hint.TLabel',foreground='#647083')
        style.configure('Good.TLabel',foreground='#1b7a3d')
        style.configure('Bad.TLabel',foreground='#b3261e')
        style.configure('TCheckbutton',background=BACKGROUND)
        style.configure('TRadiobutton',background=BACKGROUND,foreground='#202b3c')
        style.configure('TButton',padding=(12,7))
        style.configure('Link.TButton',padding=(10,3),foreground='#1c5fb8')
        style.configure('TEntry',fieldbackground='#ffffff',foreground='#202b3c',padding=5)
        style.configure('TCombobox',fieldbackground='#ffffff',foreground='#202b3c',padding=5)
        style.map('Language.TCombobox',fieldbackground=[('readonly','#ffffff')],
                  selectbackground=[('readonly','#ffffff')],selectforeground=[('readonly','#202b3c')])
        root.protocol('WM_DELETE_WINDOW',self.close)
        # Cmd+Q must not leave build commands running behind a closed app.
        if sys.platform=='darwin':root.createcommand('::tk::mac::Quit',self.close)
        self.build_ui()
        self.engine.trace_add('write',lambda *_:self.update_engine())
        self.game.trace_add('write',lambda *_:self.schedule_check())
        self.sd.trace_add('write',lambda *_:self.update_card_hint())
        self.copy.trace_add('write',lambda *_:self.update_card_hint())
        self.fit_window()
        # Before the window is on screen some labels are still measured too narrow.
        root.after(SETTLE_MS,lambda:self.fit_window(settle=True))
        root.after(100,self.poll);root.after(200,self.scan);root.after(CARD_POLL_MS,self.poll_cards)

    def build_ui(self):
        """Create the contents of the main window in the current language."""
        main=self.main=ttk.Frame(self.root,padding=(28,22));main.pack(fill='both',expand=True)
        # Packed first so the buttons stay visible even if the texts above grow.
        actions=self.actions=ttk.Frame(main);actions.pack(fill='x',side='bottom',pady=(16,0))
        author=ttk.Frame(main);author.pack(fill='x',side='bottom',pady=(10,0))
        ttk.Label(author,text=tr('Port: {name}',name=PORT_AUTHOR),style='Hint.TLabel').pack(side='left')
        ttk.Button(author,text=tr('Support the author and get port news'),style='Link.TButton',
                   command=lambda:webbrowser.open(SUPPORT_URL)).pack(side='right')
        header=ttk.Frame(main);header.pack(fill='x')
        self.language_box=ttk.Combobox(header,state='readonly',width=10,style='Language.TCombobox',
                                       values=[name for _code,name in i18n.LANGUAGES])
        self.language_box.current(i18n.CODES.index(i18n.language()))
        self.language_box.bind('<<ComboboxSelected>>',self.choose_language)
        self.language_box.pack(side='right',anchor='n')
        ttk.Label(header,text='Arx Fatalis → Nintendo 3DS',font=('TkDefaultFont',21,'bold')).pack(side='left')
        self.wrapped(main,text=tr('From your PC copy · Homebrew Launcher and FBI installation'),
                     style='Hint.TLabel').pack(fill='x',pady=(4,14))
        self.inputs=[]
        self.game_box=self.path_row(main,tr('1  Game files'),self.game,self.choose_game,
            tr('Choose your Arx Fatalis installation folder or its data folder.'),combo=True,
            below=self.check_row)
        self.sd_box=self.path_row(main,tr('2  Nintendo 3DS SD card'),self.sd,self.choose_sd,
            self.card_text,combo=True)
        self.game_box.configure(values=self.games);self.sd_box.configure(values=self.cards)
        copy=ttk.Checkbutton(main,text=tr('Copy to the selected SD card when ready'),variable=self.copy)
        copy.pack(anchor='w',pady=(0,14));self.inputs.append(copy)
        self.path_row(main,tr('3  Save packages to'),self.output,self.choose_output,
            tr('A new subfolder will be created here. Existing saves stay untouched.'))
        self.engine_block(main)
        search=ttk.Frame(main);search.pack(fill='x',pady=(0,12))
        self.scan_button=ttk.Button(search,text=tr('Search again'),command=lambda:self.scan(recheck=True));self.scan_button.pack(side='left')
        if self.scan_running:self.scan_button.configure(state='disabled')
        self.wrapped(search,textvariable=self.detected,style='Hint.TLabel',wraplength=500).pack(side='left',fill='x',expand=True,padx=(12,0))
        self.bar=ttk.Progressbar(main,mode='indeterminate');self.bar.pack(fill='x',pady=(0,10))
        self.wrapped(main,textvariable=self.status).pack(fill='x')
        self.create=ttk.Button(actions,text=tr('Create both packages'),command=self.start,state='disabled');self.create.pack(side='right')
        self.open_button=ttk.Button(actions,text=tr('Open output folder'),command=self.open_result,
                                    state='normal' if self.result else 'disabled');self.open_button.pack(side='left')
        # Packed only when there is a build to show or to cancel.
        self.log_button=ttk.Button(actions,text=tr('Show build log'),command=self.show_log)
        if self.log_available:self.log_button.pack(side='left',padx=(8,0))
        self.cancel_button=ttk.Button(actions,text=tr('Cancel'),command=self.cancel_build)
        self.status.set(render(self.status_message,tr))
        self.detected.set(render(self.detected_message,tr))
        self.set_check(self.check_message,self.check_style)
        if self.report is not None:self.details_button.configure(state='normal')
        self.update_card_hint();self.update_engine()

    def fit_window(self,settle=False):
        """Size the window to its contents: fonts and languages differ.

        It only shrinks when `settle` corrects the first estimate.
        """
        root=self.root
        mapped=root.winfo_ismapped()
        width=max(820,root.winfo_width()) if mapped else 820
        current=root.winfo_height() if mapped else 720
        # The wrapped labels need their final width before the height means anything.
        root.geometry(f'{width}x{current}');root.update()
        # All four buttons of the bottom row are shown together during a build.
        buttons=(self.create,self.open_button,self.log_button,self.cancel_button)
        narrowest=max(760,sum(button.winfo_reqwidth() for button in buttons)+16+56)
        width=max(width,narrowest)
        limit=root.winfo_screenheight()-80
        height=min(max(720,self.main.winfo_reqheight()+40),limit)
        if mapped and not settle:height=max(height,current)
        root.geometry(f'{width}x{height}');root.minsize(narrowest,height)

    def grow_window(self):
        """Make room when a longer text appears, as far as the screen allows."""
        root=self.root
        if not root.winfo_ismapped():return
        # The margin covers lines added by rewrapping when the window is made narrower.
        height=min(self.main.winfo_reqheight()+24,root.winfo_screenheight()-80)
        if height>root.winfo_height():root.geometry(f'{root.winfo_width()}x{height}')

    def choose_language(self,_event=None):
        code=i18n.CODES[self.language_box.current()]
        if self.busy or code==i18n.language():return
        i18n.set_language(code);i18n.save_settings(language=code)
        for window in (self.details_window,self.requirements_window,self.log_window):
            if window and window.winfo_exists():window.destroy()
        self.main.destroy()
        self.build_ui();self.fit_window()

    def set_status(self,message):
        self.status_message=message;self.status.set(render(message,tr))
        self.root.after_idle(self.grow_window)

    def wrapped(self,parent,wraplength=740,**options):
        """A label that wraps its text to the width it is given."""
        label=ttk.Label(parent,wraplength=wraplength,**options)
        def rewrap(event):
            if event.width>100:label.configure(wraplength=event.width-4)
        label.bind('<Configure>',rewrap)
        return label

    def secondary(self,title,geometry):
        """A secondary window and the frame for its contents, coloured like the main one.

        A bare Toplevel takes the system colour, which is dark in the macOS dark theme.
        """
        window=tk.Toplevel(self.root)
        window.configure(bg=BACKGROUND);window.title(title);window.geometry(geometry)
        body=ttk.Frame(window);body.pack(fill='both',expand=True)
        return window,body

    def path_row(self,parent,title,var,choose,hint,combo=False,below=None):
        ttk.Label(parent,text=title,font=('TkDefaultFont',11,'bold')).pack(anchor='w')
        row=ttk.Frame(parent);row.pack(fill='x',pady=(6,4))
        button=ttk.Button(row,text=tr('Browse…'),command=choose);button.pack(side='right',padx=(8,0))
        field=ttk.Combobox(row,textvariable=var) if combo else ttk.Entry(row,textvariable=var)
        field.pack(side='left',fill='x',expand=True)
        self.inputs.extend((field,button))
        text={'textvariable':hint} if isinstance(hint,tk.Variable) else {'text':hint}
        self.wrapped(parent,style='Hint.TLabel',**text).pack(fill='x',pady=(0,4 if below else 14))
        if below:below(parent)
        return field

    def check_row(self,parent):
        row=ttk.Frame(parent);row.pack(fill='x',pady=(0,12))
        self.details_button=ttk.Button(row,text=tr('Details…'),command=self.show_details,state='disabled')
        self.details_button.pack(side='right',padx=(8,0),anchor='n')
        self.check_label=self.wrapped(row,textvariable=self.check_text,style='Hint.TLabel',wraplength=560)
        self.check_label.pack(side='left',fill='x',expand=True)

    def engine_block(self,parent):
        ttk.Label(parent,text=tr('4  Engine'),font=('TkDefaultFont',11,'bold')).pack(anchor='w')
        included=ttk.Radiobutton(parent,variable=self.engine,value='included',
            text=tr('Use the included engine (version {version})',version=port_version(HERE/'runtime')))
        included.pack(anchor='w',pady=(4,0))
        self.build_radio=ttk.Radiobutton(parent,variable=self.engine,value='built',
            text=tr('Build the engine from source on this computer'))
        self.build_radio.pack(anchor='w')
        row=ttk.Frame(parent);row.pack(fill='x',pady=(2,8))
        requirements=ttk.Button(row,text=tr('Requirements…'),command=self.show_requirements)
        requirements.pack(side='right',padx=(8,0),anchor='n')
        self.engine_label=self.wrapped(row,textvariable=self.engine_text,style='Hint.TLabel',wraplength=540)
        self.engine_label.pack(side='left',fill='x',expand=True)
        self.inputs.extend((included,self.build_radio,requirements))

    def update_engine(self):
        needs,built=self.needs,self.engine.get()=='built'
        style='Hint.TLabel'
        if not needs.supported:
            text=render(needs.note,tr)
        elif needs.ready:
            text=tr('Build requirements found. The first build takes 10–20 minutes.')
        else:
            text=tr('Missing for building: {items}.',
                    items=', '.join(render(item.name,tr) for item in needs.missing))
            if built:style='Bad.TLabel'
        self.engine_text.set(text);self.engine_label.configure(style=style)
        if not needs.supported:
            self.build_radio.configure(state='disabled')
            if built:self.engine.set('included')
        elif not self.busy:
            self.build_radio.configure(state='normal')
        self.update_create()

    def check_requirements(self):
        self.needs=engine_build.prerequisites()
        self.update_engine()
        if self.requirements_window and self.requirements_window.winfo_exists():
            self.fill_requirements()

    def show_requirements(self):
        if self.requirements_window and self.requirements_window.winfo_exists():
            self.requirements_window.destroy()
        window,body=self.secondary(tr('Requirements for building the engine'),'700x580')
        self.requirements_window=window;window.transient(self.root)
        buttons=ttk.Frame(body,padding=(12,10));buttons.pack(side='bottom',fill='x')
        ttk.Button(buttons,text=tr('Close'),command=window.destroy).pack(side='right')
        ttk.Button(buttons,text=tr('Check again'),command=self.check_requirements).pack(side='left')
        install=ttk.Frame(body,padding=(12,8,12,0));install.pack(side='bottom',fill='x')
        self.install_all_button=ttk.Button(install,text=tr('Install all that is missing…'),
                                           command=self.install_all)
        self.install_log_button=ttk.Button(install,text=tr('Show log'),command=self.show_log)
        self.install_cancel_button=ttk.Button(install,text=tr('Cancel'),command=self.cancel_install)
        self.install_text=tk.StringVar()
        self.wrapped(body,textvariable=self.install_text,style='Hint.TLabel',
                     wraplength=660).pack(side='bottom',fill='x',padx=12)
        self.requirements_text=self.text_area(body)
        self.fill_requirements()

    def fill_requirements(self):
        needs=self.needs
        text=self.requirements_text
        text.configure(state='normal')
        for child in text.winfo_children():child.destroy()
        text.delete('1.0','end')
        if not needs.supported:text.insert('end',render(needs.note,tr))
        installing=self.install_cancel is not None
        brew,pacman=installers.find_brew(),installers.find_pacman()
        for number,item in enumerate(needs.items):
            if number:text.insert('end','\n\n')
            name=render(item.name,tr)
            if item.path:
                text.insert('end','✓  %s\n     %s'%(name,tr('found: {path}',path=item.path)))
                continue
            text.insert('end','✗  %s\n     %s'%(name,tr('not found. {hint}',hint=render(item.hint,tr))))
            steps=installers.actions_for(item.key,brew=brew,pacman=pacman)
            if not steps:continue
            kind=steps[0].kind
            label=(tr('Copy command') if kind=='copy' else
                   tr('Open download page…') if kind=='page' else tr('Install…'))
            if kind=='copy':text.insert('end','\n     '+steps[0].command)
            text.insert('end','\n     ')
            button=ttk.Button(text,text=label,command=lambda key=item.key:self.install([key]))
            if installing and kind!='copy':button.configure(state='disabled')
            text.window_create('end',window=button,pady=3)
        text.configure(state='disabled')
        self.update_install_row()

    def update_install_row(self):
        installing=self.install_cancel is not None
        offered=installers.plan([item.key for item in self.needs.missing],
                                brew=installers.find_brew(),pacman=installers.find_pacman())
        for button,show in ((self.install_all_button,len(self.needs.missing)>1
                             and any(action.kind in installers.INSTALLS for action in offered)),
                            (self.install_log_button,self.install_message is not None),
                            (self.install_cancel_button,installing)):
            button.pack_forget()
            if show:button.pack(side='left',padx=(0,8))
        self.install_all_button.configure(state='disabled' if installing or self.busy else 'normal')
        self.install_text.set(render(self.install_message,tr) if self.install_message else '')

    def requirements_open(self):
        return bool(self.requirements_window and self.requirements_window.winfo_exists())

    def dialog_parent(self):
        return self.requirements_window if self.requirements_open() else self.root

    def set_install(self,message):
        self.install_message=message
        if self.requirements_open():self.fill_requirements()

    def install_all(self):
        self.install([item.key for item in self.needs.missing])

    def install(self,keys):
        steps=installers.plan(keys,brew=installers.find_brew(),pacman=installers.find_pacman())
        if len(keys)==1 and steps and steps[0].kind=='copy':
            self.root.clipboard_clear();self.root.clipboard_append(steps[0].command)
            self.set_install(Message('Command copied. Run it in a terminal, then click "Check again".'))
            return
        if self.install_cancel is not None:return
        if self.busy:
            self.set_install(Message('Wait until the packages are prepared.'));return
        self.install_steps=[action for action in steps if action.kind!='copy']
        self.install_pages_only=all(action.kind=='page' for action in self.install_steps)
        # The log window now belongs to the installation.
        self.log_available=False;self.log_button.pack_forget()
        self.install_cancel=threading.Event()
        with self.log_lock:self.log_lines.clear();self.log_total=0
        self.next_install_step()

    def next_install_step(self):
        cancel=self.install_cancel
        if cancel is None:return
        if not self.install_steps:
            self.end_install(Message('The page was opened. Install the program, then click "Check again".')
                             if self.install_pages_only else
                             Message('Installation finished. The requirements were checked again.'))
            return
        action=self.install_steps.pop(0)
        approval=installers.approve(action,lambda question:messagebox.askokcancel(
            tr('Confirm installation'),render(question,tr),parent=self.dialog_parent()))
        if approval is None:
            self.end_install(Message('Installation cancelled.'));return
        self.log_file=engine_build.default_work_dir()/'install.log'
        self.set_install(Message('Installing… This can take several minutes.'))
        threading.Thread(target=self.run_install,args=(approval,cancel),daemon=True).start()

    def run_install(self,approval,cancel):
        """The worker thread of one installation step."""
        try:
            path=engine_build.default_work_dir()/'install.log'
            path.parent.mkdir(parents=True,exist_ok=True)
            with path.open('a',encoding='utf-8') as log_file:
                def record(line):
                    log_file.write(line+'\n');log_file.flush();self.append_log(line)
                try:
                    status=installers.Installer(record,cancel).perform(approval)
                except BuildCancelled:
                    raise
                except Exception as error:
                    record('ERROR: '+str(error));raise
            self.messages.put(('install',(cancel,approval.action,status,None)))
        except Exception as error:
            self.messages.put(('install',(cancel,approval.action,None,error)))

    def installed(self,cancel,action,status,error):
        if cancel is not self.install_cancel:return  # a cancelled installation
        if isinstance(error,BuildCancelled):
            self.end_install(Message('Installation cancelled.'))
        elif error is not None:
            self.end_install(Message('The installation failed. Details are in the log.'))
            messagebox.showerror(tr('Could not install'),
                render(error,tr)+'\n\n'+tr('Full log: {path}',path=self.log_file),parent=self.dialog_parent())
        elif status=='waiting':
            self.install_waiting=action
            self.set_install(Message('Finish the installation in the system window that opened. '
                                     'This list is updated automatically.'))
            self.root.after(INSTALL_POLL_MS,lambda:self.poll_install(cancel))
        else:
            self.check_requirements();self.next_install_step()

    def poll_install(self,cancel):
        if cancel is not self.install_cancel or self.install_waiting is None:return
        if installers.satisfied(self.install_waiting):
            self.install_waiting=None
            self.check_requirements();self.next_install_step()
        else:self.root.after(INSTALL_POLL_MS,lambda:self.poll_install(cancel))

    def cancel_install(self):
        if self.install_cancel is None:return
        self.install_cancel.set()
        self.end_install(Message('Installation cancelled. A system installer window or an '
                                 'administrator command that has already started may still '
                                 'be running.'))

    def end_install(self,message):
        self.install_cancel=None;self.install_waiting=None;self.install_steps=[]
        self.install_message=message
        self.check_requirements()

    def text_area(self,window):
        """A read-only, scrollable and copyable text filling a secondary window."""
        frame=ttk.Frame(window,padding=(12,12,12,0));frame.pack(fill='both',expand=True)
        scroll=ttk.Scrollbar(frame);scroll.pack(side='right',fill='y')
        # A small requested size: the window geometry decides, and the buttons keep their room.
        text=tk.Text(frame,wrap='word',width=40,height=8,yscrollcommand=scroll.set,
                     background='#ffffff',foreground='#202b3c',highlightbackground=BACKGROUND)
        text.pack(side='left',fill='both',expand=True);scroll.configure(command=text.yview)
        text.configure(state='disabled')
        # A read-only Text does not take focus by itself on macOS, which copying needs.
        text.bind('<Button-1>',lambda _event:text.focus_set())
        return text

    def append_log(self,line):
        """Called from the build thread."""
        with self.log_lock:
            self.log_lines.append(line[:LOG_LINE_LENGTH]);self.log_total+=1

    def show_log(self):
        if self.log_window and self.log_window.winfo_exists():
            self.log_window.destroy()
        window,body=self.secondary(tr('Installation log') if self.log_file.name=='install.log'
                                   else tr('Engine build log'),'860x520')
        self.log_window=window
        ttk.Button(body,text=tr('Close'),command=window.destroy).pack(side='bottom',pady=10)
        self.wrapped(body,text=tr('Full log: {path}',path=self.log_file),style='Hint.TLabel',
                     wraplength=820).pack(side='bottom',fill='x',padx=12)
        self.log_text=self.text_area(body);self.log_shown=0
        self.refresh_log(window)

    def refresh_log(self,window):
        if window is not self.log_window or not window.winfo_exists():return
        with self.log_lock:
            if self.log_total<self.log_shown:self.log_shown=-1  # a new build has started
            new=self.log_total-max(self.log_shown,0)
            lines=list(self.log_lines)[-new:] if new else []
            restart=self.log_shown<0;self.log_shown=self.log_total
        if lines or restart:
            text=self.log_text;follow=text.yview()[1]>0.999
            text.configure(state='normal')
            if restart:text.delete('1.0','end')
            text.insert('end',''.join(line+'\n' for line in lines))
            excess=int(text.index('end-1c').split('.')[0])-1-LOG_LINES
            if excess>0:text.delete('1.0','%d.0'%(excess+1))
            text.configure(state='disabled')
            if follow:text.see('end')
        self.root.after(LOG_REFRESH_MS,lambda:self.refresh_log(window))

    def cancel_build(self):
        if self.cancel is None:return
        self.cancel.set();self.cancel_button.configure(state='disabled')
        self.set_status(Message('Cancelling the build…'))

    def set_check(self,message,style='Hint.TLabel'):
        self.check_message,self.check_style=message,style
        self.check_text.set(render(message,tr));self.check_label.configure(style=style)
        self.root.after_idle(self.grow_window)

    def update_create(self):
        ready=not self.busy and self.report is not None and self.report.suitable
        if self.engine.get()=='built' and (not self.needs.ready or self.install_cancel is not None):
            ready=False
        self.create.configure(state='normal' if ready else 'disabled')

    def schedule_check(self):
        # A new generation makes the results of earlier checks obsolete.
        self.check_generation+=1;self.report=None
        if self.check_timer:self.root.after_cancel(self.check_timer);self.check_timer=None
        self.details_button.configure(state='disabled');self.update_create()
        if not self.game.get().strip():self.set_check(NO_GAME_TEXT);return
        self.set_check(Message('Checking game data…'))
        self.check_timer=self.root.after(CHECK_DELAY_MS,self.run_check)

    def run_check(self):
        self.check_timer=None
        generation,path=self.check_generation,self.game.get()
        def worker():
            try:self.messages.put(('check',(generation,inspect_game(path),None)))
            except Exception as error:self.messages.put(('check',(generation,None,error)))
        threading.Thread(target=worker,daemon=True).start()

    def checked(self,generation,report,error):
        if generation!=self.check_generation:return
        self.report=report
        if report is None:self.set_check(Message('Could not check the game data: {error}',error=error),'Bad.TLabel')
        else:
            self.set_check(summary_line(report),'Good.TLabel' if report.suitable else 'Bad.TLabel')
            self.details_button.configure(state='normal')
        self.update_create()

    def show_details(self):
        if not self.report:return
        if self.details_window and self.details_window.winfo_exists():self.details_window.destroy()
        window,body=self.secondary(tr('Game data details'),'760x520')
        self.details_window=window;window.transient(self.root)
        ttk.Button(body,text=tr('Close'),command=window.destroy).pack(side='bottom',pady=10)
        text=self.text_area(body)
        text.configure(state='normal');text.insert('1.0',format_report(self.report,tr))
        text.configure(state='disabled');text.focus_set()

    def choose_game(self):
        path=filedialog.askdirectory(parent=self.root,title=tr('Choose your Arx Fatalis installation or data folder'))
        if path:self.game.set(path)

    def choose_sd(self):
        path=filedialog.askdirectory(parent=self.root,title=tr('Choose the root of your Nintendo 3DS SD card'))
        if path:self.sd.set(path);self.copy.set(True)

    def choose_output(self):
        path=filedialog.askdirectory(parent=self.root,title=tr('Where should the packages be saved?'))
        if path:self.output.set(path)

    def poll_cards(self):
        # One scan at a time: a slow drive must not pile up threads.
        if not (self.busy or self.scan_running or self.card_scan_running):
            self.card_scan_running=True
            selected=self.sd.get().strip()
            def worker():
                self.messages.put(('cards',(find_all_cards(),selected,path_exists(selected))))
            threading.Thread(target=worker,daemon=True).start()
        self.root.after(CARD_POLL_MS,self.poll_cards)

    def apply_cards(self,cards,selected,exists):
        """Follow cards being inserted and removed. `exists` describes `selected`.

        Only cards with custom firmware are offered; the others are explained.
        """
        self.card_records=cards
        names=[str(card.path) for card in cards if card.cfw]
        appeared=names!=self.cards_seen
        self.cards=self.cards_seen=names
        self.sd_box.configure(values=names)
        # Ignore the existence test if the selection changed while scanning.
        current=self.sd.get().strip()
        gone=bool(current) and current==selected and (not exists or (current==self.auto_card and current not in names))
        if gone:
            self.sd.set('');self.copy.set(False);self.auto_card=None;current=''
        if len(names)==1 and not current and (appeared or gone):
            self.auto_card=names[0];self.sd.set(names[0]);self.copy.set(True)
        self.update_card_hint()

    def update_card_hint(self):
        selected=self.sd.get().strip()
        if selected:
            if selected in self.cards:
                text=(tr('SD card with custom firmware found: {path}. The game will be installed to it automatically.',path=selected)
                      if self.copy.get() else
                      tr('SD card with custom firmware found: {path}. Copying is turned off; tick the box below to install.',path=selected))
            else:
                text=(tr('Selected folder: {path}. The game will be installed to it automatically.',path=selected)
                      if self.copy.get() else
                      tr('Selected folder: {path}. Copying is turned off; tick the box below to install.',path=selected))
        elif len(self.cards)>1:text=tr('Several SD cards found. Choose one from the list.')
        elif self.cards:text=tr('SD card with custom firmware found: {path}. Select it to install the game.',path=self.cards[0])
        elif self.card_records:text=render(no_cfw_message(self.card_records[0].path),tr)
        else:text=tr('No SD card inserted. Packages will only be saved to your computer.')
        self.card_text.set(text)
        self.root.after_idle(self.grow_window)

    def set_detected(self,message):
        self.detected_message=message;self.detected.set(render(message,tr))

    def scan(self,recheck=False):
        if self.busy or self.scan_running:return
        self.scan_running=True;self.scan_button.configure(state='disabled')
        self.set_detected(Message('Searching Steam, GOG and SD cards…'))
        selected=self.sd.get().strip()
        def worker():
            try:games=find_games()
            except Exception:games=[]
            self.messages.put(('scan',(games,find_all_cards(),selected,path_exists(selected),recheck)))
        threading.Thread(target=worker,daemon=True).start()

    def start(self):
        if self.busy:return
        report=self.report
        if report is None or not report.suitable:return
        try:
            if not self.game.get().strip() or not game_folder(self.game.get()):
                raise LocalizedError('Choose the installed game folder containing data.pak, data2.pak, loc, sfx and speech archives.')
            if not self.output.get().strip():raise LocalizedError('Choose an output folder for the packages.')
            parent=Path(self.output.get()).expanduser().resolve()
            sd=None
            if self.copy.get():
                if not self.sd.get().strip():raise LocalizedError('Choose an SD card or turn off copying to the card.')
                sd=Path(self.sd.get()).expanduser().resolve()
                if not sd.is_dir():raise LocalizedError('The selected SD card is unavailable. Connect it and select it again.')
                if sd==Path(sd.anchor) and sys.platform!='win32':raise LocalizedError('Select the SD card, not the system root folder.')
                if parent.is_relative_to(sd) or sd.is_relative_to(parent):
                    raise LocalizedError('Save the packages on your computer, outside the SD card.')
            result=parent/('Arx-3DS-'+datetime.now().strftime('%Y%m%d-%H%M%S'))
            no_cfw=sd is not None and not inspect_card(sd).cfw
        except (ValueError,OSError) as error:
            messagebox.showerror(tr('Check selected folders'),render(error,tr),parent=self.root);return
        if no_cfw and not messagebox.askyesno(tr('No custom firmware found'),
                                              tr('This folder does not look like the SD card of a console with custom firmware. Copy the game there anyway?'),
                                              icon='warning',default='no',parent=self.root):
            return
        built=self.engine.get()=='built'
        if built and (not self.needs.ready or self.install_cancel is not None):return
        skip_reason=None if sd else card_skip_reason(self.card_records)
        self.busy=True;self.create.configure(state='disabled');self.scan_button.configure(state='disabled')
        self.open_button.configure(state='disabled')
        for widget in self.inputs:widget.configure(state='disabled')
        self.language_box.configure(state='disabled')
        self.bar.start(12);self.set_status(Message('Preparing packages. You can minimize this window.'))
        cancel=None
        if built:
            cancel=self.cancel=threading.Event()
            with self.log_lock:self.log_lines.clear();self.log_total=0
            self.set_status(BUILDING_TEXT)
            self.log_available=True;self.log_file=engine_build.log_path()
            self.log_button.pack(side='left',padx=(8,0))
            self.cancel_button.configure(state='normal');self.cancel_button.pack(side='right',padx=(0,8))
        game=self.game.get()
        threading.Thread(target=self.prepare,args=(game,result,sd,report,cancel,skip_reason),daemon=True).start()

    def prepare(self,game,result,sd,report,cancel,skip_reason):
        """The worker thread: build the engine if asked to, then create the packages."""
        runtime=None
        if cancel is not None:
            try:
                runtime=engine_build.build_engine(self.append_log,cancel)
                if cancel.is_set():raise BuildCancelled
            except BuildCancelled:
                self.messages.put(('cancelled',None));return
            except Exception as error:
                self.messages.put(('build_error',error));return
            self.messages.put(('built',None))
        try:
            created=create_packages(game,result,sd,lambda text:self.messages.put(('progress',text)),report,
                                    runtime=runtime,skip_reason=skip_reason)
            self.messages.put(('done',(created,sd)))
        except Exception as error:
            detail=traceback.format_exc()
            try:
                result.mkdir(parents=True,exist_ok=True)
                (result/'preparation-error.txt').write_text(detail,encoding='utf-8')
            except OSError:pass
            self.messages.put(('error',error))

    def end_build(self):
        self.cancel=None;self.cancel_button.pack_forget()

    def finished(self):
        self.busy=False;self.bar.stop();self.scan_button.configure(state='normal')
        self.end_build()
        for widget in self.inputs:widget.configure(state='normal')
        self.language_box.configure(state='readonly')
        self.update_engine()

    def poll(self):
        try:
            while True:
                kind,value=self.messages.get_nowait()
                if kind=='scan':
                    self.scan_running=False
                    if not self.busy:self.scan_button.configure(state='normal')
                    games,cards,selected,exists,recheck=value
                    self.games=list(map(str,games))
                    self.game_box.configure(values=self.games)
                    if not self.game.get() and len(games)==1:self.game.set(str(games[0]))
                    elif recheck and not self.busy:self.schedule_check()
                    if not self.busy:self.apply_cards(cards,selected,exists)
                    self.set_detected(Message('Found: {games} game installation(s), {cards} SD card(s). You can change the selection.',
                                              games=len(games),cards=len(self.cards)))
                    if not self.busy:self.set_status(Message('Choose your folders, then click Create both packages.'))
                elif kind=='check':self.checked(*value)
                elif kind=='cards':
                    self.card_scan_running=False
                    if not self.busy:self.apply_cards(*value)
                elif kind=='progress':
                    if value.startswith('Checking '):text=Message('Checking game data…')
                    elif value.startswith('Copying '):text=Message('Copying game archive: {name}',name=value[8:])
                    elif value.startswith('Generating '):text=Message('Preparing the menu, items and port changes…')
                    elif value.startswith('Writing '):text=Message('Creating Homebrew Launcher and FBI ZIP packages…')
                    elif value.startswith('Installing '):text=Message('Copying to the SD card and verifying files…')
                    elif value.startswith('SD updated'):text=Message('SD card updated and files verified.')
                    else:continue
                    self.set_status(text)
                elif kind=='install':self.installed(*value)
                elif kind=='built':
                    self.end_build();self.set_status(Message('Engine built. Preparing packages…'))
                elif kind=='cancelled':
                    self.finished();self.set_status(Message('Build cancelled. Nothing was created.'))
                elif kind=='build_error':
                    self.finished();self.set_status(Message('The engine could not be built.'))
                    self.root.update_idletasks()
                    messagebox.showerror(tr('Could not build the engine'),
                        render(value,tr)+'\n\n'+tr('Full log: {path}',path=engine_build.log_path()),parent=self.root)
                elif kind=='done':
                    self.finished();self.result,sd=value;self.open_button.configure(state='normal')
                    self.set_status(Message('Done! Both packages and BUILD-INFO.txt have been saved. SD card updated. Safely eject it before removal.')
                                    if sd else Message('Done! Both packages and BUILD-INFO.txt have been saved. Open the output folder to copy the files to an SD card later.'))
                    self.root.update_idletasks()
                    messagebox.showinfo(tr('Packages ready'),tr('Your Homebrew and FBI packages are ready.\n\n{path}\n\nBUILD-INFO.txt records which game data was used.\n\nFor a HOME Menu icon, install cias/arx.cia using FBI.',path=self.result),parent=self.root)
                elif kind=='error':
                    self.finished();self.set_status(Message('Preparation stopped. Check your game files and available disk space.'))
                    self.root.update_idletasks()
                    messagebox.showerror(tr('Could not prepare the game'),friendly_error(value),parent=self.root)
        except queue.Empty:pass
        self.root.after(100,self.poll)

    def open_result(self):
        if not self.result:return
        if sys.platform=='darwin':subprocess.Popen(['open',str(self.result)])
        elif sys.platform=='win32':os.startfile(str(self.result))
        else:subprocess.Popen(['xdg-open',str(self.result)])

    def close(self):
        if self.cancel is not None:
            messagebox.showinfo(tr('Engine build in progress'),tr('The engine is being built. Click Cancel to stop it, or wait for it to finish.'),parent=self.root)
        elif self.install_cancel is not None:
            messagebox.showinfo(tr('Installation in progress'),tr('Something is being installed. Click Cancel in the requirements window, or wait for it to finish.'),parent=self.root)
        elif self.busy:
            messagebox.showinfo(tr('Preparation in progress'),tr('Please wait for preparation and SD copying to finish before closing the app.'),parent=self.root)
        else:self.root.destroy()


def path_exists(path):
    if not path:return False
    try:return Path(path).expanduser().is_dir()
    except (OSError,RuntimeError):return False


def friendly_error(error):
    """The error in the user's language, with advice for the kinds that have some."""
    if isinstance(error,EditionError):
        advice=tr('These files differ from the supported full PC game version 1.21. Select an unmodified installation.')
    elif isinstance(error,SpaceError) or (isinstance(error,OSError) and (error.errno==errno.ENOSPC or getattr(error,'winerror',None)==112)):
        advice=tr('There is not enough free space on your computer or SD card.')
    elif isinstance(error,DamagedRuntimeError):
        advice=tr('The app runtime is missing or damaged. Download and extract the complete app archive again.')
    else:return render(error,tr)
    return advice+'\n\n'+render(error,tr)


def build_for_verification(work):
    """Build the engine without the GUI, as the check of a packaged app."""
    work=Path(work);work.mkdir(parents=True,exist_ok=True)
    with (work/'verify-build.log').open('w',encoding='utf-8') as log:
        def record(line):
            log.write(line+'\n');log.flush()
        return engine_build.build_engine(record,work=work)


def verify_bundle():
    from game_data import HERE
    import PIL,numpy,pakfat,blast,game_check
    from apparatus_icon import render
    assert (HERE/'runtime/arx.cia').is_file()
    assert (HERE/'menu-scene/build.py').is_file()
    if getattr(sys,'frozen',False):assert engine_build.SOURCE_ZIP.is_file()
    target=Path(os.environ.get('ARX_APP_VERIFY_RESULT',str(Path.home()/'arx-app-verification.json')))
    result={'ok':True,'version':port_version(HERE/'runtime'),'pillow':PIL.__version__,'numpy':numpy.__version__}
    try:
        for code in i18n.CODES:
            if code!='en':i18n.load_catalog(code)
        result['languages']=list(i18n.CODES)
        runtime=None
        if os.environ.get('ARX_APP_VERIFY_BUILD_ENGINE'):
            runtime=build_for_verification(os.environ['ARX_APP_VERIFY_BUILD_ENGINE'])
            result.update(engine_built=True,engine_version=port_version(runtime),engine_sha256={
                name:hashlib.sha256((runtime/name).read_bytes()).hexdigest()
                for name in ('arx.3dsx','arx.cia')})
        if os.environ.get('ARX_APP_VERIFY_GAME'):
            create_packages(Path(os.environ['ARX_APP_VERIFY_GAME']),Path(os.environ['ARX_APP_VERIFY_OUTPUT']),
                            runtime=runtime)
    except Exception as error:
        target.write_text(json.dumps({'ok':False,'error':str(error),'detail':traceback.format_exc()}))
        sys.exit(1)
    target.write_text(json.dumps(result))


def main():
    if '--verify-bundle' in sys.argv:
        verify_bundle();return
    root=tk.Tk();App(root);root.mainloop()


if __name__=='__main__':main()
