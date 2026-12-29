;;; Loads the ANSI test suite, runs each test on arterial and reports the counts. Run by tests/ansi.sh.
;;; A test becomes a program: the suite's own definitions that it mentions, directly or not, and then its form.
(require :sb-posix)
(defpackage :runner (:use :cl) (:shadow #:load))
(in-package :runner)
(defvar *arterial* nil "The program under test.")
(defvar *suite* (sb-posix:getenv "ANSI_SUITE") "The suite's directory, with a slash at its end.")
(defvar *work* nil)
(defvar *results* nil)
(defvar *seconds* "10" "How long a test may take.")
(defun standard-p (s) (and (symbolp s) (eq s (find-symbol (symbol-name s) :cl)) (eq (nth-value 1 (find-symbol (symbol-name s) :cl)) :external)))

;;; Loading. Every top-level form is evaluated, and those that define a name are kept.
(defvar *definitions* (make-hash-table)) ; name -> the forms that define it, latest first, as (order . form)
(defvar *functions* (make-hash-table)) ; the same for names of functions and macros, which count only where such a name can stand
(defvar *logical-translation-setups* (make-hash-table :test 'equalp)) ; evaluated suite setup, host -> exact translation form
(defvar *order* 0)
(defvar *broken* '())
(defvar *files* (make-hash-table :test 'equal)) ; the name of a test -> its file
(defun slot-functions (form)
  "The names of the readers, writers and accessors that a DEFCLASS or DEFINE-CONDITION makes."
  (when (and (member (car form) '(defclass define-condition)) (listp (fourth form)))
    (loop for slot in (fourth form)
          when (consp slot)
            append (loop for (option value) on (cdr slot) by #'cddr
                         when (member option '(:reader :writer :accessor)) collect (if (consp value) (second value) value)))))
(defun same-macro-form-p (a b)
  "Compare reread definitions. EQUAL misses fresh SBCL commas and EQUALP folds string case."
  (labels ((same (x y)
             (if (and (sb-int:comma-p x) (sb-int:comma-p y))
                 (and (= (sb-int:comma-kind x) (sb-int:comma-kind y))
                      (tree-equal (sb-int:comma-expr x) (sb-int:comma-expr y) :test #'same))
                 (equal x y))))
    (and b (not (circular-p a)) (not (circular-p b)) (tree-equal a b :test #'same))))
(defun note-names (names functions form replaces)
  "Notes FORM under NAMES and FUNCTIONS. The suite's framework is left out, and standard names, which other DEF... forms only mention."
  ;; A repeated load of the same macro must leave it before its users.
  (when (and replaces (eq (car form) 'defmacro)
             (same-macro-form-p form (cdar (gethash (second form) *functions*))))
    (return-from note-names))
  (let ((entry (cons (incf *order*) form)))
    (flet ((add (names table)
             (dolist (name (remove-duplicates names))
               (when (and name (symbolp name) (not (member (symbol-package name) (list (find-package :rt) (find-package :cl)))))
                 ;; A later function or variable replaces an earlier one; methods and the like add up.
                 (setf (gethash name table) (if replaces (list entry) (cons entry (gethash name table))))))))
      (add names *definitions*) (add functions *functions*))))
(defun names-defined-by (form)
  "Two lists: the names that FORM defines, and those of functions and macros."
  (let ((name (second form)))
    ;; (setf name), or (name option...)
    (when (consp name) (setf name (if (eq (car name) 'setf) (second name) (car name))))
    (cond ((eq (car form) 'defstruct) (names-of-structure form))
          ((and (eq (car form) 'defmethod) (standard-p name))
           ;; A method on a standard function belongs to the suite's classes that it is for.
           (loop for parameter in (find-if #'listp (cddr form)) until (member parameter lambda-list-keywords)
                 when (and (consp parameter) (symbolp (second parameter)) (not (standard-p (second parameter)))) collect (second parameter)))
          ((member (car form) '(defun defmacro defgeneric defmethod defsetf)) (values '() (list name)))
          (t (values (list name) (slot-functions form))))))
(defun names-defined-inside (forms)
  "The same for what stands in FORMS, however deep."
  (let ((all '()) (functions '()))
    (dolist (f forms)
      (when (and (consp f) (symbolp (car f)))
        (multiple-value-bind (a b)
            (cond ((or (definition-p f) (eq (car f) 'defstruct)) (names-defined-by f))
                  ((named f '("PROGN" "MULTIPLE-VALUE-LIST" "LET" "LET*" "FLET" "LABELS" "MACROLET" "LOCALLY")) (names-defined-inside (cdr f))))
          (setf all (append a all) functions (append b functions)))))
    (values all functions)))
(defun definition-p (form)
  (and (consp form) (symbolp (car form)) (eql (search "DEF" (symbol-name (car form))) 0) (consp (cdr form)) (standard-p (car form))
       ;; NOTE-STRUCTURE notes structures once they are made.
       (not (member (car form) '(defstruct defpackage)))
       ;; The suite wraps two standard macros under their own names; programs use the standard ones.
       (not (member (princ-to-string (second form)) '("HANDLER-CASE" "HANDLER-BIND") :test #'string=))))
(defun named (form names) (member (symbol-name (car form)) names :test #'string=))
(defun note (form)
  (when (and (consp form) (symbolp (car form)))
    (cond ((named form '("PROGN" "EVAL-WHEN" "WHEN" "UNLESS" "IGNORE-ERRORS" "REPORT-AND-IGNORE-ERRORS")) (mapc #'note (cdr form)))
          ((and (named form '("EVAL")) (consp (second form)) (eq (car (second form)) 'quote)) (note (second (second form))))
          ;; DEFCLASS-WITH-TESTS keeps what DEFCLASS returns in a variable. Both names need both.
          ((and (eq (car form) 'setq) (definition-p (third form)) (null (cdddr form)))
           (multiple-value-bind (names functions) (names-defined-by (third form))
             (note-names (cons (second form) names) functions `(defparameter ,@(cdr form)) nil)))
          ((named form '("LET" "LET*" "FLET" "LABELS" "MACROLET" "LOCALLY"))
           ;; What is defined inside belongs to its surroundings.
           (multiple-value-bind (names functions) (names-defined-inside (cdr form)) (note-names names functions form nil)))
          ;; (DECLAIM (SPECIAL ...)) is all that some variables have.
          ((eq (car form) 'declaim)
           (dolist (d (cdr form))
             (when (and (consp d) (eq (car d) 'special)) (dolist (name (cdr d)) (note-names (list name) '() `(declaim (special ,name)) nil)))))
          ((and (named form '("DEFPARAMETER" "DEFVAR")) (consp (cddr form)) (some #'identity (multiple-value-list (names-defined-inside (list (third form))))))
           ;; A variable that keeps what a definition returned. Whoever needs what is defined needs this form.
           (multiple-value-bind (names functions) (names-defined-inside (list (third form)))
             (note-names (cons (second form) names) functions form nil)))
          ((definition-p form)
           (multiple-value-bind (names functions) (names-defined-by form)
             ;; (DEFUN (SETF NAME) ...) is noted under NAME as well, and must not replace NAME's own definition.
             (note-names names functions form (and (member (car form) '(defun defmacro defvar defparameter defconstant)) (atom (second form))))))
          ((and (macro-function (car form)) (not (standard-p (car form))) (not (eq (symbol-package (car form)) (find-package :rt)))
                (not (named form '("DEFSTRUCT*" "DEFSTRUCT-WITH-TESTS"))))
           ;; A macro of the suite, whose expansion may define something.
           (let ((expansion (ignore-errors (macroexpand-1 form)))) (when expansion (note expansion)))))))
(defun logical-translation-hosts (form)
  "Hosts assigned by an evaluated suite-level form, through ordinary evaluation wrappers."
  (when (and (consp form) (symbolp (car form)))
    (cond ((eq (car form) 'setf)
           (loop for (place value) on (cdr form) by #'cddr
                 when (and (consp place) (eq (car place) 'logical-pathname-translations))
                   collect (second place)))
          ((member (car form) '(progn eval-when locally ignore-errors))
           (mapcan #'logical-translation-hosts (cdr form))))))
(defun note-logical-translation-setups (form)
  "Keeps evaluated host translations as data, including physical pathnames resolved by the suite."
  (dolist (host (logical-translation-hosts form))
    (handler-case
        (let ((translations (logical-pathname-translations host)))
          (setf (gethash host *logical-translation-setups*)
                `(setf (logical-pathname-translations ,host) ',translations)))
      (error () nil))))
(defun logical-translation-setups ()
  (loop for host in (sort (loop for host being the hash-keys of *logical-translation-setups* collect host)
                          #'string< :key #'string)
        collect (gethash host *logical-translation-setups*)))
(defun private-translation-setups (root)
  "The setups, with physical translations into the suite moved under ROOT, which holds the test's own copy of the sandbox."
  (flet ((private (to)
           (let ((name (and (pathnamep to) (not (typep to 'logical-pathname)) (namestring to))))
             (if (and name (eql (search *suite* name) 0))
                 (pathname (concatenate 'string root (subseq name (length *suite*))))
                 to))))
    (loop for (operator place (nil translations)) in (logical-translation-setups)
          collect `(,operator ,place ',(loop for (from to . rest) in translations collect (list* from (private to) rest))))))
(defvar *scratch-maker* nil "The id of ENSURE-DIRECTORIES-EXIST.8, which makes scratch/ in the sandbox. Later tests write there.")
(defun scratch-made-p (id)
  "Whether the suite, run in its order, has made scratch/ before the test ID."
  (unless *scratch-maker*
    (setf *scratch-maker* (or (loop for entry in (entries) for i from 1
                                    when (string= (princ-to-string (slot-of "NAME" entry)) "ENSURE-DIRECTORIES-EXIST.8") return i)
                              0)))
  (< 0 *scratch-maker* id))
(defun logical-translation-setup-needed-p (forms)
  "Whether these forms use a logical pathname or a suite-registered logical host."
  (let ((hosts (loop for host being the hash-keys of *logical-translation-setups* collect (string host))))
    (let ((seen (make-hash-table :test 'eq)))
      (labels ((host-namestring-p (s)
               (some (lambda (host)
                       (let ((prefix (concatenate 'string host ":")))
                         (or (search prefix s :test #'char-equal) (string-equal s host))))
                     hosts))
             (walk (x)
               (cond ((stringp x) (host-namestring-p x))
                     ((pathnamep x) (typep x 'logical-pathname))
                     ((symbolp x) (or (eq x 'logical-pathname)
                                      (eq x 'logical-pathname-translations)))
                     ((consp x)
                      (unless (gethash x seen)
                        (setf (gethash x seen) t)
                        (or (walk (car x)) (walk (cdr x)))))
                     (t nil))))
        (some #'walk forms)))))
(defun names-of-structure (form)
  "The name that a DEFSTRUCT defines, and those of its functions. It has been made already."
  (let* ((name (if (consp (second form)) (car (second form)) (second form))) (names '()) (prefix (format nil "~a-" name))
         (made (ignore-errors (sb-kernel:find-defstruct-description name))))
    (labels ((add (x) (when (and x (symbolp x)) (pushnew x names)))
             (called (&rest parts) (find-symbol (format nil "~{~a~}" parts) *package*)))
      (add (called "MAKE-" name)) (add (called "COPY-" name)) (add (called name "-P"))
      (when (consp (second form))
        (dolist (option (cdr (second form)))
          (when (eq option :conc-name) (setf prefix ""))
          (when (consp option)
            (when (eq (car option) :conc-name) (setf prefix (if (second option) (string (second option)) "")))
            (when (member (car option) '(:constructor :copier :predicate)) (add (second option))))))
      (dolist (slot (cddr form))
        (let ((slot (if (consp slot) (car slot) slot)))
          (when (symbolp slot) (add (if (string= prefix "") slot (called prefix slot))))))
      ;; The accessors of the slots that it includes.
      (when made (dolist (slot (sb-kernel:dd-slots made)) (add (sb-kernel:dsd-accessor-name slot)))))
    (values (list name) names)))
(defun structures-in (form)
  "The DEFSTRUCTs at top level in FORM, also those under a condition."
  (when (and (consp form) (symbolp (car form)))
    (cond ((named form '("DEFSTRUCT" "DEFSTRUCT*" "DEFSTRUCT-WITH-TESTS")) (list form))
          ((named form '("PROGN" "EVAL-WHEN" "WHEN" "UNLESS" "IGNORE-ERRORS" "REPORT-AND-IGNORE-ERRORS")) (loop for f in (cdr form) append (structures-in f))))))
(defun read-as-another-lisp (in) (let ((*features* (remove :sbcl *features*))) (read in nil in)))
(defun load (file &rest options)
  (declare (ignore options))
  (let* ((path (merge-pathnames file)) (*load-pathname* path) (*load-truename* (truename path))
         (*package* *package*) (*readtable* *readtable*))
    (with-open-file (in path :external-format :utf-8)
      ;; What the suite has for SBCL alone is no part of a test here.
      (loop for form = (read-as-another-lisp in) until (eq form in)
            do (handler-case (handler-bind ((warning #'muffle-warning)) (eval form))
                 (error (e) (push (list (file-namestring path) form e) *broken*)))
               (note-logical-translation-setups form)
               (note form)
               (dolist (structure (structures-in form))
                 (multiple-value-bind (names functions) (names-of-structure structure)
                   (note-names names functions (cons 'defstruct (cdr structure)) nil)))
               (note-tests (enough-namestring (truename path) (truename *suite*))))))
  t)
(defvar *seen* nil "The part of the suite's list of tests whose files are known.")
(defun entries () (cdr (symbol-value (find-symbol "*ENTRIES*" :rt))))
(defvar *limits-of-its-own* '("APPLY.4") "Tests whose value is a limit of the Lisp under test, while the suite is read by another one.")
(defun ask-its-own-limit ()
  "Turns each of those from FORM => #.LIMIT into (EQL FORM LIMIT) => T."
  (dolist (entry (entries))
    (when (member (princ-to-string (slot-of "NAME" entry)) *limits-of-its-own* :test #'string=)
      (funcall (fdefinition (list 'setf (find-symbol "FORM" :rt))) `(eql ,(slot-of "FORM" entry) (min 10000 (1- call-arguments-limit))) entry)
      (funcall (fdefinition (list 'setf (find-symbol "VALS" :rt))) '(t) entry))))
(defun slot-of (slot entry) (funcall (find-symbol slot :rt) entry))
(defun note-tests (file)
  (when (and (find-package :rt) (find-symbol "*ENTRIES*" :rt) (boundp (find-symbol "*ENTRIES*" :rt)))
    (loop for rest = (if *seen* (cdr *seen*) (entries)) while rest
          do (setf *seen* rest (gethash (princ-to-string (slot-of "NAME" (car rest))) *files*) file))))
(defun load-suite ()
  (let ((*default-pathname-defaults* (pathname *suite*)) (*package* (find-package :cl-user))
        (*standard-output* (make-broadcast-stream)) (*error-output* (make-broadcast-stream)))
    (set (intern "*EXTRINSIC-SYMBOLS*" :cl-user) '(load)) ; so that the suite calls this LOAD
    (let ((plain (intern "COMPILE-AND-LOAD" :cl-user)) (auxiliary (intern "COMPILE-AND-LOAD*" :cl-user)))
      (setf (fdefinition plain) (lambda (file &rest options)
                                    (declare (ignore options))
                                    ;; A file beside the one that asks for it.
                                    (load (if (probe-file file) file (merge-pathnames file (directory-namestring *load-pathname*)))))
            (fdefinition auxiliary)
            (lambda (file &rest options)
              (declare (ignore options)) (load (merge-pathnames file (concatenate 'string *suite* "auxiliary/"))))))
    (load "rt-package.lsp") (load "rt.lsp") (load "cl-test-package.lsp")
    (setf *package* (find-package :cl-test))
    (dolist (file '("ansi-aux-macros.lsp" "random-aux.lsp" "ansi-aux.lsp"))
      (when (string= file "random-aux.lsp") (load "universe.lsp"))
      (load (concatenate 'string "auxiliary/" file)))
    (load "cl-symbol-names.lsp") (load "notes.lsp")
    ;; gclload2.lsp only names the directories to load.
    (load "gclload2.lsp")))
(defun check-logical-translation-setups ()
  "Checks that captured setup forms preserve the suite's evaluated translation values."
  (dolist (form (logical-translation-setups))
    (let* ((place (second form)) (host (second place)) (quoted (third form)))
      (assert (and (consp quoted) (eq (car quoted) 'quote)))
      (assert (equal (second quoted) (logical-pathname-translations host)))))
  t)

;;; Writing programs.
(defun map-symbols (f x &optional operator)
  "Calls F on each symbol in X, and whether it stands where a function's name can: first in a list, or in #' or a quote."
  (loop (cond ((sb-impl::comma-p x) (setf x (sb-impl::comma-expr x)))
              ;; A macro or #. of the suite may have put the function itself there.
              ((and (functionp x) (symbolp (sb-kernel:%fun-name x))) (setf x (sb-kernel:%fun-name x) operator t))
              ((atom x) (when (and x (symbolp x)) (funcall f x operator)) (return))
              ;; (SETF NAME) is the name of a function.
              ((and (eq (car x) 'setf) (consp (cdr x)) (null (cddr x)) (symbolp (second x)))
               (map-symbols f (second x) t) (return))
              ;; (:REPORT NAME) in DEFINE-CONDITION names a report function.
              ((and (eq (car x) :report) (consp (cdr x)) (null (cddr x)) (symbolp (second x)))
               (funcall f (second x) t) (return))
              ((and (member (car x) '(function quote)) (consp (cdr x)) (symbolp (second x)))
               (map-symbols f (second x) t) (return))
              ;; SATISFIES, TRACE and UNTRACE name functions too.
              ((and (member (car x) '(satisfies trace untrace)) (listp (cdr x)) (every #'symbolp (cdr x)))
               (dolist (name x) (when name (funcall f name t)))
               (return))
              ;; The short form of DEFSETF names the function that stores.
              ((and (eq (car x) 'defsetf) (consp (cdr x)) (consp (cddr x)) (third x) (symbolp (third x)))
               (funcall f (pop x) t) (funcall f (pop x) t) (funcall f (pop x) t)
               (loop while (consp x) do (map-symbols f (pop x)))
               (return))
              ((and (member (car x) '(let let* do do* prog prog*)) (consp (cdr x)) (consp (second x)))
               ;; What stands first in a binding is a variable.
               (let ((operator (pop x)) (bindings (pop x)))
                 (funcall f operator t)
                 (loop while (consp bindings)
                       do (let ((b (pop bindings)))
                            (if (and (consp b) (symbolp (car b)))
                                (progn (when (car b) (funcall f (car b) nil)) (loop while (consp (cdr b)) do (pop b) (map-symbols f (car b))))
                                (map-symbols f b)))))
               (loop while (consp x) do (map-symbols f (pop x)))
               (return))
              (t (map-symbols f (pop x) t)
                 (loop while (consp x) do (map-symbols f (pop x)))))))
(defun circular-p (x &aux (budget 200000))
  (labels ((walk (x) (loop while (consp x) do (when (minusp (decf budget)) (return-from circular-p t)) (walk (pop x)))))
    (walk x) nil))
(defun names-one-symbol-twice-p (x &aux (seen '()))
  "True if a symbol without a package stands in X more than once. Without labels it would be read as several."
  (labels ((walk (x)
             (cond ((sb-impl::comma-p x) (walk (sb-impl::comma-expr x)))
                   ((consp x) (loop while (consp x) do (walk (pop x))) (when x (walk x)))
                   ((and x (symbolp x) (null (symbol-package x)))
                    (when (member x seen) (return-from names-one-symbol-twice-p t))
                    (push x seen)))))
    (walk x) nil))
(defun needed (form)
  "The definitions FORM depends on, in the order the suite makes them."
  (let ((seen (make-hash-table)) (found '()))
    (labels ((visit (x) (unless (circular-p x) (map-symbols #'look x)))
             (look (s operator)
               (loop for entry in (append (gethash s *definitions*) (when operator (gethash s *functions*)))
                     unless (gethash entry seen)
                       do (setf (gethash entry seen) t) (push entry found) (visit (cdr entry)))))
      (visit form))
    (mapcar #'cdr (sort found #'< :key #'car))))
(defun check-helper-order ()
  "Check reloads using private tables so no synthetic forms enter the suite."
  (let ((*functions* (make-hash-table)) (*definitions* (make-hash-table)) (*order* 0)
        (*package* (find-package :runner))
        (source "(defmacro probe (x) `(list ,x \"A\"))"))
    (note (read-from-string source))
    (note '(defun consumer () (probe 1)))
    (note (read-from-string source))
    (assert (equal (mapcar #'second (needed '(consumer))) '(probe consumer)))
    (note (read-from-string "(defmacro probe (x) `(list ,x \"a\"))"))
    (assert (equal (mapcar #'second (needed '(consumer))) '(consumer probe)))))
(defun suite-package (x)
  "The package that the suite made and X names, or NIL."
  (let ((p (and (or (stringp x) (symbolp x)) x
                (or (find-package x)
                    ;; A test may take a part of a longer string.
                    (find-if (lambda (p &aux (n (package-name p))) (and (> (length n) 2) (eql (mismatch n (string x)) (length n)))) (list-all-packages))))))
    (and p (not (sb-ext:package-locked-p p))
         (not (member (package-name p) '("CL-TEST" "KEYWORD" "COMMON-LISP" "COMMON-LISP-USER" "RUNNER") :test #'string=)) p)))
(defvar *package-operators* '(find-symbol intern export unexport import shadow shadowing-import unintern use-package unuse-package find-package
                              package-name package-nicknames package-use-list package-used-by-list package-shadowing-symbols delete-package
                              rename-package make-package defpackage in-package do-symbols do-external-symbols with-package-iterator
                              apropos apropos-list packagep loop))
(defun package-form (p)
  "What makes a package as the suite left it."
  (let ((home (package-name p)) (exported '()) (own '()) (imported '()))
    (do-symbols (s p)
      (multiple-value-bind (found how) (find-symbol (symbol-name s) p)
        (when (and (eq found s) (not (eq how :inherited)))
          (when (eq how :external) (push (symbol-name s) exported))
          (cond ((eq (symbol-package s) p) (unless (eq how :external) (push (symbol-name s) own)))
                ((symbol-package s)
                 (push (list (if (member s (package-shadowing-symbols p)) :shadowing-import-from :import-from)
                             (package-name (symbol-package s)) (symbol-name s))
                       imported))))))
    (flet ((clause (key names) (when names (list (cons key (sort (remove-duplicates names :test #'string=) #'string<))))))
      `(defpackage ,home (:use ,@(mapcar #'package-name (package-use-list p)))
         ,@(clause :nicknames (copy-list (package-nicknames p)))
         ,@(clause :shadow (loop for s in (package-shadowing-symbols p) when (eq (symbol-package s) p) collect (symbol-name s)))
         ,@imported
         ,@(clause :intern (set-difference own (mapcar #'symbol-name (package-shadowing-symbols p)) :test #'string=))
         ,@(clause :export exported)))))
(defun packages-of (forms expected &aux (found '()) (named '()) (asks nil))
  "Makes the package of the tests, those that the suite made and that FORMS mention by a symbol or by name, and goes into the first.
EXPECTED: the name and values of the test. Its text makes their symbols, which a program that asks about packages can find."
  (labels ((add (p) (when (and p (not (member p found))) (mapc #'add (mapcar #'suite-package (mapcar #'package-name (package-use-list p)))) (pushnew p found)))
           (walk (x) (loop (cond ((sb-impl::comma-p x) (setf x (sb-impl::comma-expr x)))
                                 ((atom x)
                                  (cond ((packagep x) (add (suite-package (package-name x))))
                                        ((or (stringp x) (keywordp x)) (push x named))
                                        ((and x (symbolp x))
                                         (when (member x *package-operators*) (setf asks t))
                                         (if (symbol-package x) (add (suite-package (package-name (symbol-package x)))) (push x named))))
                                  (return))
                                 (t (walk (pop x)))))))
    (unless (circular-p forms) (walk forms))
    ;; "A" names a package only for a program that asks about packages.
    (when asks (unless (circular-p expected) (walk expected)) (mapc #'add (mapcar #'suite-package named)))
    `((defpackage "CL-TEST" (:use "COMMON-LISP")) ,@(mapcar #'package-form (reverse found)) (in-package "CL-TEST")
      ,@(when asks `(',expected)))))
(defstruct (read-time (:print-object (lambda (x out) (format out "#.~s" (read-time-form x))))) form)
(defun with-objects-by-name (x)
  "X with a form for each package, class and function that a macro or #. of the suite put there, as such objects have no printed form."
  (cond ((packagep x) `(find-package ,(package-name x)))
        ((typep x 'class) (make-read-time :form `(find-class ',(class-name x))))
        ((and (functionp x) (symbolp (sb-kernel:%fun-name x)) (fboundp (sb-kernel:%fun-name x)))
         (make-read-time :form `(symbol-function ',(sb-kernel:%fun-name x))))
        ((or (atom x) (eq (car x) 'quote)) x)
        (t (loop with result = '() while (consp x) do (push (with-objects-by-name (pop x)) result)
                 finally (return (nreconc result x))))))
(defmacro with-suite-syntax (&body body)
  `(with-standard-io-syntax
     (let ((*package* (find-package :cl-test)) (*print-readably* nil) (*print-pretty* t) (*print-right-margin* 100000))
       ,@body)))
(defvar *named* (make-hash-table)) ; an uninterned symbol of the suite -> the one written for it
(defun name-for (s)
  "A symbol of the suite's package for the uninterned S, of the same name if no other has it, because names of functions are made from it."
  (or (gethash s *named*)
      (setf (gethash s *named*)
            (loop for i from 0 for name = (symbol-name s) then (format nil "~a-NAMELESS-~d" s i)
                  unless (find-symbol name :cl-test) return (intern name :cl-test)))))
(defun with-shared-symbols-named (forms)
  "FORMS, where an uninterned symbol that two of them mention has a package. Written one by one, each form would read another symbol."
  (let ((seen '()) (names '()))
    (dolist (form forms)
      (let ((own '()))
        (unless (circular-p form) (map-symbols (lambda (s operator) (declare (ignore operator)) (unless (symbol-package s) (pushnew s own))) form))
        (dolist (s own)
          (when (and (member s seen) (not (assoc s names))) (push (cons s (name-for s)) names)))
        (setf seen (append own seen))))
    (if names (mapcar (lambda (form) (if (circular-p form) form (sublis names form))) forms) forms)))
(defun write-program (id form definitions)
  "Writes the program. True if no other Lisp can read it: it holds an object without a printed form, or a name of SBCL's own."
  (let ((text (with-output-to-string (out)
                (with-suite-syntax
                  (dolist (x (with-shared-symbols-named (append definitions (list form))))
                    (unless (circular-p x) (setf x (with-objects-by-name x)))
                    (let ((*print-circle* (or (circular-p x) (names-one-symbol-twice-p x)))) (prin1 x out) (terpri out)))))))
    (with-open-file (out (format nil "~a/~d.lisp" *work* id) :direction :output :external-format :utf-8) (write-string text out))
    (or (search "#<" text) (search "SB-" text))))

;;; The suite's helpers for tests of errors need COMPILE or EVAL, and WITH-STANDARD-IO-SYNTAX. These ask the same questions
;;; of the condition, except whether it can be printed readably. SIGNALS-ERROR's
;;; compiled form gets its own SAFETY level. An inline form keeps its caller's.
(defvar *helpers* '("(defun printable-p (x) (if (stringp (prin1-to-string x)) t nil))"
 "(defmacro signals-error (form error-name &key (safety 3) (name nil name-p) inline)
    `(handler-case (progn ,(if inline form `(locally (declare (optimize (safety ,safety))) ,form)) nil)
       (,error-name (c)
         ,(cond ((eq error-name 'type-error) '(if (typep (type-error-datum c) (type-error-expected-type c)) nil (printable-p c)))
                ((and name-p (or (eq error-name 'undefined-function) (eq error-name 'unbound-variable)))
                 `(if (eq (cell-error-name c) ',name) (printable-p c) nil))
                (t '(printable-p c))))))"
 "(defmacro signals-type-error (var datum-form form &key safety inline)
    `(let ((,var ,datum-form))
       (handler-case (progn ,form nil)
         (type-error (c)
           (cond ((not (eql ,var (type-error-datum c))) (list :datum-mismatch ,var (type-error-datum c)))
                 ((typep (type-error-datum c) (type-error-expected-type c)) :is-typep)
                 (t (printable-p c)))))))"))
(defvar *helper-forms* '())
(defvar *printable-in-standard-syntax* nil "PRINTABLE-P for a test inside WITH-STANDARD-IO-SYNTAX, which would ask that everything can be read back. The suite's own doesn't ask that either.")
(defun use-helpers ()
  (let ((*package* (find-package :cl-test)))
    (dolist (text *helpers*)
      (let ((form (read-from-string text))) (push form *helper-forms*) (setf (gethash (second form) *functions*) (list (cons 0 form)))))
    (setf *printable-in-standard-syntax* (read-from-string "(defun printable-p (x) (let ((*print-readably* nil)) (if (stringp (prin1-to-string x)) t nil)))"))
    (push *printable-in-standard-syntax* *helper-forms*)
    ;; The one function of the framework that tests call, as the suite defines it.
    (let ((form (read-from-string "(defun my-aref (a &rest args) (apply #'aref a args))"))) (setf (gethash (second form) *functions*) (list (cons 0 form))))))
(defun with-fitting-helpers (form definitions)
  (if (block found (map-symbols (lambda (s operator) (declare (ignore operator)) (when (eq s 'with-standard-io-syntax) (return-from found t))) form))
      (substitute-if *printable-in-standard-syntax* (lambda (d) (and (eq (car d) 'defun) (eq (second d) (second *printable-in-standard-syntax*)))) definitions)
      definitions))

;;; Judging. OUTPUT holds a line for each definition and one for the test itself.
(defvar *mark* "--- value of the test" "The line before the value of the test itself, since the test may print, too.")
(defun one-value (form)
  "FORM as one whose only value is the list of its values, as only the first is printed and the suite compares all. It prints the mark last."
  (let ((v (intern "VALUES-OF-THE-TEST" :cl-test)))
    `(let ((,v (multiple-value-list ,form))) (princ ,(format nil "~%~a~%" *mark*)) ,v)))
(defun matches (line values)
  (let ((expected values))
    (handler-case (with-suite-syntax
                    (multiple-value-bind (x end) (read-from-string line)
                      (and (= end (length line)) (funcall (find-symbol "EQUALP-WITH-CASE" :rt) x expected))))
      (error () nil))))
(defun starts-with (prefix line) (and line (eql (mismatch prefix line) (length prefix))))
(defun judge (status output definitions values unreadable lacks)
  "The verdict, and the line that explains it."
  ;; A string in the result of the test itself may hold line breaks.
  (let* ((mark (position *mark* output :test #'equal :from-end t))
         (own (cond (mark (nthcdr (1+ mark) output)) ((nthcdr definitions output)) (t (last output))))
         (line (format nil "~{~a~^~%~}" own)))
    (cond ((= status 3) (values :refused line))
          ;; 1 if a line reports an error, else 0.
          ((/= status (if (some (lambda (l) (starts-with "ERROR " l)) output) 1 0)) (values :crashed (format nil "status ~d ~a" status (or (car output) ""))))
          ((and unreadable (equal (car (last output)) "ERROR READER-ERROR")) (values :unrunnable "the program cannot be written as text"))
          ((< (length output) (1+ definitions)) (values :fail (format nil "~d lines of output" (length output))))
          ;; The program lacks something the suite made in a way this file didn't notice.
          ((or (starts-with "ERROR UNDEFINED-FUNCTION" line) (starts-with "ERROR UNBOUND-VARIABLE" line))
           (values (if (with-suite-syntax
                         (let ((s (ignore-errors (read-from-string (subseq line (1+ (position #\Space line :from-end t)))))))
                           (and s (symbolp s) (or (fboundp s) (boundp s)))))
                       :unrunnable :fail)
                   line))
          ;; Such a test may expect an error, and then any error would do.
          ((and lacks (matches line values)) (values :fail (format nil "right only without ~a, which does not exist here" lacks)))
          ((matches line values) :pass)
          (t (values :fail line)))))
(defun standard-functions (text)
  "Those of the names in TEXT that the standard gives a function or operator, as one string, or NIL."
  (let ((names (loop with start = 0 for end = (and text (position #\Space text :start start)) while end
                     collect (subseq text start end) do (setf start (1+ end)))))
    (let ((standard (remove-duplicates (remove-if-not (lambda (n) (let ((s (find-symbol n :cl))) (and s (fboundp s)))) names) :test #'string=)))
      (when standard (format nil "~{~a~^ ~}" standard)))))
(defun run-programs (*work*)
  "Runs every program and returns a table from its number to (status functions-that-do-not-exist . output lines)."
  (sb-ext:run-program "/bin/bash"
    ;; Two processes for each test and no more, because there are 22,000. HEAD ends a program that prints without end;
    ;; the tests after it then have no result, which stops the report. Standard error is kept apart: its first line says why
    ;; a program was refused, and the reports of errors are no part of the answers.
    ;; Each program runs in a fresh copy of the suite's sandbox, so that tests of files neither race nor see what others left.
    (list "-c" "run() { for p; do p2=${p##*/}; echo \"=== ${p2%.lisp}\"; d=${p%.lisp}.suite; mkdir \"$d\" && cp -R \"$ANSI_SANDBOX\" \"$d/sandbox\" || exit 2
                  [ ! -e \"${p%.lisp}.scratch\" ] || mkdir \"$d/sandbox/scratch\" || exit 2
                  (cd \"$d/sandbox\" && exec timeout $seconds \"$0\" --print-values \"$p\" 2>\"$p.err\"); s=$?; rm -rf -- \"$d\"; why=
                  [ $s -le 1 ] || read -r why <\"$p.err\"; why=${why#*refused: }; why=${why#*reader]: }
                  if [ $s -le 1 ] && [ -s \"$p.err\" ]; then e=$(<\"$p.err\")
                    while [[ $e == *'there is no function '* ]]; do e=${e#*there is no function }; why+=\"${e%%[[:space:]]*} \"; done; fi
                  printf '\\n=== end %s %s\\n' $s \"$why\"; done; }
                export -f run; export seconds=$2
                find \"$1\" -name '*.lisp' -print0 | xargs -0 -P 2 -n 40 bash -c 'run \"$@\" | head -c 50000000 >\"$1.out\"' \"$0\""
          *arterial* *work* *seconds*)
    :output nil :error *error-output*)
  (let ((table (make-hash-table)) (id nil))
    (dolist (file (directory (concatenate 'string *work* "/*.out")) table)
      (with-open-file (in file :external-format :latin-1)
        ;; Each result: === ID, the output, a line break and === end STATUS.
        (loop with lines for line = (read-line in nil) while line
              do (cond ((starts-with "=== end " line)
                        ;; The added line break makes an empty line when the output already ended in one.
                        (when (equal (car lines) "") (pop lines))
                        (multiple-value-bind (status end) (parse-integer line :start 8 :junk-allowed t)
                          (let ((why (when (< (1+ end) (length line)) (subseq line (1+ end)))))
                            (when (and why (> status 1)) (push why lines) (setf why nil))
                            (setf (gethash id table) (list* status (standard-functions why) (or (nreverse lines) (list "")))))))
                       ((starts-with "=== " line) (setf id (parse-integer line :start 4) lines '()))
                       (t (push line lines))))))))

(defun report (verdicts)
  "VERDICTS: a list of (verdict name line)."
  (with-open-file (out *results* :direction :output :if-exists :supersede)
    (loop for (verdict name line) in verdicts do (format out "~(~a~)~c~a~c~a~%" verdict #\Tab name #\Tab (or line ""))))
  (flet ((those (verdict) (remove verdict verdicts :key #'car :test-not #'eq)))
    (dolist (verdict '(:crashed :fail))
      (loop for (nil name line) in (those verdict) repeat 20 do (format t "~a ~a: ~a~%" verdict name line)))
    (let ((reasons (make-hash-table :test 'equal)))
      (dolist (v (those :refused)) (incf (gethash (third v) reasons 0)))
      (format t "most common refusals:~%")
      (loop for (reason . n) in (sort (loop for r being the hash-keys of reasons using (hash-value n) collect (cons r n))
                                      #'> :key #'cdr)
            repeat 12 do (format t "~7d ~a~%" n reason)))
    (format t "ansi:~{ ~d ~(~a~),~} of ~d; ~d forms of the suite did not load~%"
            (loop for verdict in '(:pass :fail :refused :crashed :unrunnable) collect (length (those verdict)) collect verdict)
            (length verdicts) (length *broken*))
    (with-open-file (out (format nil "~a/done" *work*) :direction :output) (write-line "done" out))
    (if (or (those :fail) (those :crashed)) 1 0)))

;;; Several processes, because one takes 20 s to write the programs alone. Each does every Nth test from start to end.
(defun with-prerequisites (name form)
  "Wraps a stateful suite test with the prerequisite it documents as having run before it."
  (if (string= (princ-to-string name) "TYPES.9A")
      (let ((setup (find-symbol "TYPES.9-BODY" :cl-test))
            (failed (intern "PREREQUISITE-FAILED" :cl-test)))
        `(let ((,failed (,setup))) (if ,failed (list :prerequisite-failed ,failed) ,form)))
      form))
(defun verdicts (entries)
  "Writes and runs the programs of ENTRIES, a list of (id . entry), and returns their (id verdict name line)."
  (progn
    (let* ((tests (loop for (id . entry) in entries
                        collect (let* ((form (with-prerequisites (slot-of "NAME" entry) (slot-of "FORM" entry)))
                                       (own (with-fitting-helpers form (needed form)))
                                       (definitions (append (packages-of (cons form own) (cons (slot-of "NAME" entry) (slot-of "VALS" entry)))
                                                            (when (logical-translation-setup-needed-p (cons form own))
                                                              (private-translation-setups (format nil "~a/~d.suite/" *work* id)))
                                                            own)))
                                  (when (scratch-made-p id)
                                    (close (open (format nil "~a/~d.scratch" *work* id) :direction :output :if-exists :supersede)))
                                  (list id (slot-of "NAME" entry) (intersection own *helper-forms*) (length definitions) (slot-of "VALS" entry)
                                        (write-program id (one-value form) definitions)))))
           (results (run-programs *work*)))
      (loop for (id name helped definitions values unreadable) in tests
            collect (destructuring-bind (status lacks . output) (or (gethash id results) (error "no result for ~a" name))
                      (multiple-value-bind (verdict line) (judge status output definitions values unreadable lacks)
                        (when (and (eq verdict :pass) helped) (setf line "with our helper"))
                        ;; As text, so that the parent needs no package to read it.
                        (list id verdict (princ-to-string name) (substitute #\Space #\Newline (or line "")))))))))
(defun share (entries n of)
  "Runs in a process of its own: the verdicts on every OFth entry from N on, written to a file."
  (setf *work* (format nil "~a/~d" *work* n))
  (ensure-directories-exist (concatenate 'string *work* "/"))
  (let ((mine (verdicts (loop for e in entries for i from 0 when (= (mod i of) n) collect e))))
    (with-open-file (out (concatenate 'string *work* "/verdicts") :direction :output :external-format :utf-8)
      (with-standard-io-syntax (prin1 mine out)))))

(defun chosen (entries only)
  "Those of ENTRIES whose name or file is a line of the file ONLY; all without it."
  (if (or (null only) (string= only ""))
      entries
      (let ((lines (make-hash-table :test 'equalp)) (used 0))
        (with-open-file (in only) (loop for l = (read-line in nil) while l do (setf l (string-trim " " l)) (unless (string= l "") (setf (gethash l lines) t))))
        (let ((names (make-hash-table :test 'equalp)))
          (loop for e in entries for n = (princ-to-string (slot-of "NAME" (cdr e))) do (setf (gethash n names) t (gethash (gethash n *files*) names) t))
          (loop for l being the hash-keys of lines unless (gethash l names) do (incf used) (format t "no test or file of the suite: ~a~%" l)))
        (when (plusp used) (sb-ext:exit :code 2 :abort nil))
        (loop for e in entries for n = (princ-to-string (slot-of "NAME" (cdr e)))
              when (or (gethash n lines) (gethash (gethash n *files*) lines)) collect e))))
(defun main ()
  (destructuring-bind (arterial work results only processes seconds) (last sb-ext:*posix-argv* 6)
    (setf *arterial* arterial *work* work *results* results *seconds* seconds)
    (let* ((entries (chosen (loop for entry in (entries) for id from 1 collect (cons id entry)) only))
           (processes (max 1 (min (parse-integer processes) (length entries))))
           (children (progn
                       (finish-output)
                       (loop for n below processes
                             collect (let ((pid (sb-posix:fork)))
                                       (when (zerop pid)
                                         (handler-case (progn (share entries n processes) (sb-ext:exit :code 0 :abort t))
                                           (error (e) (format *error-output* "~a~%" e) (finish-output *error-output*)
                                             (sb-ext:exit :code 1 :abort t))))
                                       pid)))))
      (when (null entries) (error "the suite defined no tests: ~s" *broken*))
      (dolist (pid children)
        (unless (eql (nth-value 1 (sb-posix:waitpid pid 0)) 0) (error "a process that runs tests failed")))
      (let ((all (sort (loop for n below processes
                             append (with-open-file (in (format nil "~a/~d/verdicts" *work* n) :external-format :utf-8)
                                      (with-standard-io-syntax (read in))))
                       #'< :key #'car)))
        (unless (equal (mapcar #'car all) (mapcar #'car entries)) (error "some tests have no verdict"))
        (sb-ext:exit :code (report (mapcar #'cdr all)))))))

(check-helper-order)
(load-suite)
(check-logical-translation-setups)
(ask-its-own-limit)
(use-helpers)
;; A saved image starts at once; loading the suite takes seven seconds.
(let ((image (sb-posix:getenv "ANSI_IMAGE_TO_SAVE")))
  (if image
      (sb-ext:save-lisp-and-die image :toplevel (lambda () (sb-ext:disable-debugger) (main)))
      (main)))
