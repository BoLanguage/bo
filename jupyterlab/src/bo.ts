import { LanguageSupport, StreamLanguage, StringStream } from '@codemirror/language';

import { adapterNames, primitiveActions, primitiveNames } from './generated';


interface BoState {
  qualifier: string | null;
  qualifiedAction: boolean;
  inString: boolean; // a string that began on an earlier line goes on
}


const number = /^[+-]?(?:[0-9]+\.[0-9]*|\.[0-9]+|[0-9]+)(?:[eE][+-]?[0-9]+)?$/;


function isDelimiter(character: string | undefined): boolean {
  if (character === undefined) {
    return true;
  }
  return /\s/.test(character) || '();"'.includes(character);
}


function readToken(stream: StringStream): string {
  let token = '';
  while (!stream.eol() && !isDelimiter(stream.peek())) {
    token += stream.next() ?? '';
  }
  return token;
}


// Reads a string up to its closing quote, or to the end of the line if it goes on to the next one.
function readString(stream: StringStream, state: BoState): void {
  let escaped = false;
  while (!stream.eol()) {
    const character = stream.next() ?? '';
    if (character === '"' && !escaped) {
      state.inString = false;
      return;
    }
    escaped = character === '\\' && !escaped;
  }
  state.inString = true;
}


const boLanguage = StreamLanguage.define<BoState>({
  startState: () => ({ qualifier: null, qualifiedAction: false, inString: false }),
  token: (stream, state) => {
    if (state.inString) {
      readString(stream, state);
      return 'string';
    }
    if (state.qualifiedAction) {
      if (stream.peek() === '.') {
        stream.next();
        return 'punctuation';
      }
      const action = readToken(stream);
      state.qualifiedAction = false;
      const qualified = state.qualifier === null ? null : `${state.qualifier}.${action}`;
      state.qualifier = null;
      return primitiveActions.has(action) || (qualified !== null && adapterNames.has(qualified))
        ? 'keyword'
        : 'variableName';
    }
    if (stream.eatSpace()) {
      return null;
    }
    const character = stream.peek() ?? '';
    if (character === ';') {
      stream.skipToEnd();
      return 'comment';
    }
    if (character === '"') {
      stream.next();
      readString(stream, state);
      return 'string';
    }
    if (character === '(' || character === ')') {
      stream.next();
      return 'punctuation';
    }
    const token = readToken(stream);
    if (token.startsWith('__')) {
      return 'variableName.special';
    }
    if (token && stream.peek() === '.') {
      state.qualifier = token;
      state.qualifiedAction = true;
      return 'typeName';
    }
    if (number.test(token)) {
      return 'number';
    }
    return adapterNames.has(token) || primitiveNames.has(token) ? 'keyword' : 'variableName';
  }
});


export function bo(): LanguageSupport {
  return new LanguageSupport(boLanguage);
}
