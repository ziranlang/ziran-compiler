#include "swing_delegate_types.h"

static const char *plaf_storage(Java *j, const char *owner) {
  if ((!strncmp(owner, "javax.swing.plaf.basic.BasicBorders.", 36) ||
       !strncmp(owner, "javax.swing.plaf.metal.MetalBorders.", 36)) &&
      sdk_public_type(j, owner)) {
    return "$UIBorder";
  }
  if (!strcmp(owner, "javax.swing.plaf.IconUIResource")) {
    return "$IconResource";
  }
  if (ui_delegate_type(j, owner)) {
    return !strncmp(owner + 17, "multi.Multi", 11) ? "$MultiUIDelegate" : "$UIDelegate";
  }
  if (!strcmp(owner, "javax.swing.Icon") ||
      (!strncmp(owner, "javax.swing.plaf.metal.MetalIconFactory.", 40) &&
       sdk_public_type(j, owner))) {
    return "$PlafIcon";
  }

  static const struct {
    const char *name, *type;
  } types[] = {{"SizeSequence", "$SizeSequence"},
               {"ToolTipManager", "$ToolTips"},
               {"plaf.basic.BasicArrowButton", "$Arrow"},
               {"plaf.metal.MetalScrollButton", "$Arrow"},
               {"LookAndFeel", "$LookValue"},
               {"plaf.multi.MultiLookAndFeel", "$LookValue"},
               {"plaf.nimbus.NimbusLookAndFeel", "$LookValue"},
               {"plaf.synth.SynthLookAndFeel", "$LookValue"},
               {"DefaultListCellRenderer", "$CellRenderer"},
               {"DefaultListCellRenderer.UIResource", "$CellRenderer"},
               {"plaf.basic.BasicComboBoxRenderer", "$CellRenderer"},
               {"plaf.basic.BasicComboBoxRenderer.UIResource", "$CellRenderer"},
               {"table.DefaultTableCellRenderer", "$CellRenderer"},
               {"table.DefaultTableCellRenderer.UIResource", "$CellRenderer"},
               {"tree.DefaultTreeCellRenderer", "$CellRenderer"},
               {"ListCellRenderer", "$CellRenderer"},
               {"tree.TreeCellRenderer", "$CellRenderer"},
               {"table.TableCellRenderer", "$CellRenderer"},
               {"DefaultCellEditor", "$CellEditor"},
               {"CellEditor", "$CellEditor"},
               {"tree.TreeCellEditor", "$CellEditor"},
               {"table.TableCellEditor", "$CellEditor"},
               {"AbstractCellEditor", "$CellEditor"},
               {"UIDefaults", "$UIDefaults"},
               {"UIManager.LookAndFeelInfo", "$LookInfo"},
               {"plaf.metal.MetalTheme", "$MetalTheme"},
               {"plaf.metal.OceanTheme", "$MetalTheme"},
               {"plaf.metal.DefaultMetalTheme", "$MetalTheme"},
               {"plaf.metal.MetalLookAndFeel", "$LookValue"},
               {"plaf.InputMapUIResource", "$KeyMap"},
               {"plaf.ActionMapUIResource", "$KeyMap"},
               {"plaf.ComponentInputMapUIResource", "$KeyMap"},
               {"plaf.ColorUIResource", "$AColor"},
               {"plaf.FontUIResource", "$AFont"},
               {"plaf.InsetsUIResource", "$Insets"},
               {"plaf.DimensionUIResource", "$Box"},
               {"plaf.BorderUIResource", "$Border"},
               {NULL, NULL}};

  if (strncmp(owner, "javax.swing.", 12)) {
    return NULL;
  }
  for (int i = 0; types[i].name; i++) {
    if (!strcmp(owner + 12, types[i].name)) {
      return types[i].type;
    }
  }
  if (!strncmp(owner + 12, "plaf.BorderUIResource.", 22) &&
      strstr(owner + 34, "BorderUIResource")) {
    return "$Border";
  }
  return NULL;
}

static const char *plaf_call(Java *j) {
  const char *delegate = delegate_call(j);
  if (delegate) {
    return delegate;
  }
  Lexer look;
  const char *owners[] = {"javax.swing.plaf.metal.MetalLookAndFeel",
                          "javax.swing.UIManager", "javax.swing.plaf.BorderUIResource",
                          NULL};
  for (int i = 0; owners[i]; i++) {
    const char *m = sdk_call(j, owners[i], &look);
    if (!m) {
      continue;
    }
    const char *fn = NULL, *type = "java.lang.Object", *arg = NULL;
    if (i == 0) {
      if (!strcmp(m, "setCurrentTheme")) {
        fn = "$setTheme";
        type = "void";
      } else if (!strcmp(m, "getCurrentTheme")) {
        fn = "$theme";
        type = "javax.swing.plaf.metal.MetalTheme";
      } else if (!strncmp(m, "get", 3)) {
        fn = format(j, "$theme().%s", m);
        type = strstr(m, "Font") ? "javax.swing.plaf.FontUIResource"
                                 : "javax.swing.plaf.ColorUIResource";
      }
    } else if (i == 1) {
      if (!strncmp(m, "get", 3) || !strcmp(m, "put")) {
        fn = format(j, "$uiDefaults().%s", m);
        if (!strcmp(m, "getDefaults")) {
          type = "javax.swing.UIDefaults";
        }
      }
    } else if (!strncmp(m, "get", 3) && strstr(m, "BorderUIResource")) {
      fn = "$resourceBorder";
      arg = format(j, "'%.*s'", (int)strlen(m) - 19, m + 3);
      type = "javax.swing.border.Border";
    }
    if (!fn) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->swing = 1;
    write_word(j, fn);
    argument_list(j, arg);
    return type;
  }
  return NULL;
}
