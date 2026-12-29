const enum Choice {
  Yes = 1
}

function identity(Choice: number) {
  return Choice;
}

const accepted = identity(Choice.Yes);
