@@re 1
    // no return 
==>
    return NULL;
@@re 1
(    for \(i = 0; i < dvd_image_data_max; i\+\+\) *\r?\n    \{)
==>
\1
        dvd_image_data[i].file_name = strdup(dvd_image_data[i].file_name); /* made upper case below; it is a constant */
